#include "common.h"
#include <algorithm>
#include <csignal>
#include <iostream>
#include <map>
#include <poll.h>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

struct Node {
    int id;
    pid_t pid;
    long long last;
    bool warned;
};

int main() {
    int owner = getpid();
    void *ctx = zmq_ctx_new();
    void *first = nullptr;
    std::vector<Node> nodes;
    long long interval = 0;
    int pending = 0;
    std::map<int, int> pending_by_id;
    auto find_node = [&](int id) {
        return std::find_if(nodes.begin(), nodes.end(), [=](const Node &n) { return n.id == id; });
    };
    auto connect_first = [&](int id) {
        if (first) zmq_close(first);
        first = nullptr;
        if (id != -1) {
            first = pair_socket(ctx);
            zmq_connect(first, address(owner, id).c_str());
        }
    };
    auto process_message = [&](const std::string &message) {
        std::istringstream in(message);
        char type; int id;
        if (!(in >> type >> id)) return;
        auto node = find_node(id);
        if (node != nodes.end() && type == 'H') {
            node->last = now_ms();
            node->warned = false;
        } else if (type == 'R') {
            std::string value; std::getline(in, value);
            if (value.rfind(" Error:", 0) == 0) std::cout << "Error:" << id << ":" << value.substr(7) << std::endl;
            else std::cout << "Ok:" << id << ":" << value << std::endl;
            if (pending_by_id[id] > 0) { --pending_by_id[id]; --pending; }
        }
    };
    auto wait_reply = [&](int id, const std::string &expected, int timeout) {
        long long until = now_ms() + timeout;
        while (now_ms() < until) {
            if (!first) break;
            zmq_pollitem_t item = {first, 0, ZMQ_POLLIN, 0};
            zmq_poll(&item, 1, 50);
            if (item.revents & ZMQ_POLLIN) {
                std::string message = receive_text(first);
                if (message == "A " + std::to_string(id) + " " + expected) return true;
                process_message(message);
            }
        }
        return false;
    };
    auto request = [&](int id, const std::string &command, const std::string &reply) {
        if (!send_text(first, std::to_string(id) + " " + command)) return false;
        return wait_reply(id, reply, 1200);
    };
    auto reachable = [&](int id) { return request(id, "PING", "ping"); };
    auto run = [&](const std::string &line) {
        std::istringstream in(line);
        std::string command; int id;
        if (!(in >> command)) return;
        if (command == "create") {
            int parent = -1;
            if (!(in >> id) || id == -1) { std::cout << "Error: Invalid id" << std::endl; return; }
            in >> parent;
            if (find_node(id) != nodes.end()) { std::cout << "Error: Already exists" << std::endl; return; }
            auto p = parent == -1 ? nodes.end() : find_node(parent);
            if (parent != -1 && p == nodes.end()) { std::cout << "Error: Parent not found" << std::endl; return; }
            if (parent != -1 && !reachable(parent)) { std::cout << "Error: Parent is unavailable" << std::endl; return; }
            size_t pos = parent == -1 ? 0 : (size_t)(p - nodes.begin()) + 1;
            int next = pos < nodes.size() ? nodes[pos].id : -1;
            std::string a = std::to_string(owner), b = std::to_string(id), c = std::to_string(next);
            pid_t pid = fork();
            if (pid == 0) {
                execl("./node", "node", a.c_str(), b.c_str(), c.c_str(), (char *)nullptr);
                _exit(1);
            }
            if (pid < 0) { std::cout << "Error: fork" << std::endl; return; }
            if (parent == -1) connect_first(id);
            else if (!request(parent, "LINK " + std::to_string(id), "link")) {
                kill(pid, SIGKILL); waitpid(pid, nullptr, 0);
                std::cout << "Error: Parent is unavailable" << std::endl; return;
            }
            nodes.insert(nodes.begin() + pos, {id, pid, now_ms(), false});
            bool connected = false;
            for (int i = 0; i < 4 && !connected; ++i) connected = reachable(id);
            if (!connected) {
                if (parent == -1) connect_first(next);
                else request(parent, "LINK " + std::to_string(next), "link");
                kill(pid, SIGKILL); waitpid(pid, nullptr, 0);
                nodes.erase(nodes.begin() + pos);
                std::cout << "Error: Node failed to start" << std::endl; return;
            }
            if (interval > 0) request(id, "HEART " + std::to_string(interval), "heart");
            std::cout << "Ok: " << pid << std::endl;
        } else if (command == "remove") {
            if (!(in >> id)) { std::cout << "Error: Invalid id" << std::endl; return; }
            auto it = find_node(id);
            if (it == nodes.end()) { std::cout << "Error: Not found" << std::endl; return; }
            if (!reachable(id)) { std::cout << "Error: Node is unavailable" << std::endl; return; }
            // Не разрываем список, пока ответы на уже отправленные задачи в пути.
            long long deadline = now_ms() + 5000;
            while (pending > 0 && now_ms() < deadline) {
                zmq_pollitem_t item = {first, 0, ZMQ_POLLIN, 0};
                zmq_poll(&item, 1, 50);
                if (item.revents & ZMQ_POLLIN) process_message(receive_text(first));
            }
            if (pending > 0) { std::cout << "Error: Tasks are still running" << std::endl; return; }
            size_t pos = it - nodes.begin();
            int next = pos + 1 < nodes.size() ? nodes[pos + 1].id : -1;
            int parent = pos == 0 ? -1 : nodes[pos - 1].id;
            pid_t pid = it->pid;
            if (!request(id, "STOP", "stop")) { std::cout << "Error: Node is unavailable" << std::endl; return; }
            waitpid(pid, nullptr, 0);
            if (parent == -1) connect_first(next);
            else if (!request(parent, "LINK " + std::to_string(next), "link")) {
                std::cout << "Error: Parent is unavailable" << std::endl; return;
            }
            nodes.erase(nodes.begin() + pos);
            std::cout << "Ok" << std::endl;
        } else if (command == "exec") {
            if (!(in >> id)) { std::cout << "Error: Invalid id" << std::endl; return; }
            if (find_node(id) == nodes.end()) { std::cout << "Error:" << id << ": Not found" << std::endl; return; }
            if (!reachable(id)) { std::cout << "Error:" << id << ": Node is unavailable" << std::endl; return; }
            std::string rest; std::getline(in, rest);
            if (send_text(first, std::to_string(id) + " EXEC" + rest)) { ++pending; ++pending_by_id[id]; }
            else std::cout << "Error:" << id << ": Node is unavailable" << std::endl;
        } else if (command == "heartbit") {
            long long value;
            if (!(in >> value) || value <= 0) { std::cout << "Error: Invalid time" << std::endl; return; }
            interval = value;
            for (auto &node : nodes) {
                node.last = now_ms(); node.warned = false;
                request(node.id, "HEART " + std::to_string(interval), "heart");
            }
            std::cout << "Ok" << std::endl;
        } else if (command == "exit") {
            // Конец ввода обрабатывается главным циклом.
        } else std::cout << "Error: Unknown command" << std::endl;
    };

    std::string input;
    bool eof = false;
    long long last_check = now_ms();
    while (!eof || pending > 0) {
        zmq_pollitem_t items[] = {{nullptr, STDIN_FILENO, ZMQ_POLLIN, 0}, {first, 0, ZMQ_POLLIN, 0}};
        zmq_poll(items, first ? 2 : 1, 50);
        if (first && (items[1].revents & ZMQ_POLLIN)) process_message(receive_text(first));
        pollfd stdin_state = {STDIN_FILENO, POLLIN, 0};
        poll(&stdin_state, 1, 0);
        if (!eof && (stdin_state.revents & (POLLIN | POLLHUP))) {
            char buffer[4096]; ssize_t n = read(STDIN_FILENO, buffer, sizeof(buffer));
            if (n <= 0) { eof = true; if (!input.empty()) run(input); }
            else {
                input.append(buffer, n);
                size_t pos;
                while ((pos = input.find('\n')) != std::string::npos) {
                    std::string line = input.substr(0, pos); input.erase(0, pos + 1);
                    if (line == "exit") { eof = true; break; }
                    run(line);
                }
            }
        }
        if (eof && pending > 0 && now_ms() - last_check >= 2000) {
            for (auto entry : pending_by_id) {
                if (entry.second > 0 && !reachable(entry.first)) {
                    int count = pending_by_id[entry.first];
                    for (int i = 0; i < count; ++i)
                        std::cout << "Error:" << entry.first << ": Node is unavailable" << std::endl;
                    pending -= count;
                    pending_by_id[entry.first] = 0;
                }
            }
            last_check = now_ms();
        }
        if (interval > 0) for (auto &node : nodes) {
            if (!node.warned && now_ms() - node.last >= 4 * interval) {
                std::cout << "Heartbit: node " << node.id << " is unavailable now" << std::endl;
                node.warned = true;
            }
        }
    }
    if (first) zmq_close(first);
    for (auto &node : nodes) kill(node.pid, SIGTERM);
    for (auto &node : nodes) {
        waitpid(node.pid, nullptr, 0);
        std::string path = "/tmp/oslab_" + std::to_string(owner) + "_" + std::to_string(node.id);
        unlink(path.c_str());
    }
    zmq_ctx_term(ctx);
}
