#include "common.h"
#include <condition_variable>
#include <deque>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc != 4) return 1;
    int owner = std::stoi(argv[1]);
    int id = std::stoi(argv[2]);
    int next = std::stoi(argv[3]);
    void *ctx = zmq_ctx_new();
    void *up = pair_socket(ctx);
    if (zmq_bind(up, address(owner, id).c_str()) != 0) return 1;
    void *down = nullptr;
    auto link = [&](int child) {
        if (down) zmq_close(down);
        down = nullptr;
        if (child != -1) {
            down = pair_socket(ctx);
            zmq_connect(down, address(owner, child).c_str());
        }
    };
    link(next);

    std::mutex mutex;
    std::condition_variable ready;
    std::deque<std::string> tasks, results;
    bool finish = false;
    std::thread calculator([&] {
        for (;;) {
            std::string task;
            {
                std::unique_lock<std::mutex> lock(mutex);
                ready.wait(lock, [&] { return finish || !tasks.empty(); });
                if (finish && tasks.empty()) break;
                task = std::move(tasks.front());
                tasks.pop_front();
            }
            std::istringstream input(task);
            long long n = 0, x, sum = 0;
            input >> n;
            bool valid = n >= 1 && n <= 100000000;
            for (long long i = 0; valid && i < n; ++i) {
                if (!(input >> x)) valid = false;
                else sum += x;
            }
            std::string result = valid ? std::to_string(sum) : "Error: invalid numbers";
            std::lock_guard<std::mutex> lock(mutex);
            results.push_back("R " + std::to_string(id) + " " + result);
        }
    });

    long long interval = 0, last = now_ms();
    bool running = true;
    while (running) {
        zmq_pollitem_t items[] = {{up, 0, ZMQ_POLLIN, 0}, {down, 0, ZMQ_POLLIN, 0}};
        zmq_poll(items, down ? 2 : 1, 20);
        if (down && (items[1].revents & ZMQ_POLLIN)) send_text(up, receive_text(down));
        if (items[0].revents & ZMQ_POLLIN) {
            std::string message = receive_text(up);
            std::istringstream in(message);
            int target;
            std::string command;
            if (!(in >> target >> command)) continue;
            if (target != id) {
                send_text(down, message);
            } else if (command == "LINK") {
                int child; in >> child;
                link(child);
                send_text(up, "A " + std::to_string(id) + " link");
            } else if (command == "PING") {
                send_text(up, "A " + std::to_string(id) + " ping");
            } else if (command == "HEART") {
                in >> interval;
                last = now_ms();
                send_text(up, "A " + std::to_string(id) + " heart");
            } else if (command == "EXEC") {
                std::string task; std::getline(in, task);
                { std::lock_guard<std::mutex> lock(mutex); tasks.push_back(task); }
                ready.notify_one();
            } else if (command == "STOP") {
                send_text(up, "A " + std::to_string(id) + " stop");
                usleep(50000);
                running = false;
            }
        }
        {
            std::lock_guard<std::mutex> lock(mutex);
            while (!results.empty()) { send_text(up, results.front()); results.pop_front(); }
        }
        if (interval > 0 && now_ms() - last >= interval) {
            send_text(up, "H " + std::to_string(id));
            last = now_ms();
        }
    }
    { std::lock_guard<std::mutex> lock(mutex); finish = true; }
    ready.notify_one(); calculator.join();
    if (down) zmq_close(down);
    zmq_close(up); zmq_ctx_term(ctx);
    std::string path = "/tmp/oslab_" + std::to_string(owner) + "_" + std::to_string(id);
    unlink(path.c_str());
}
