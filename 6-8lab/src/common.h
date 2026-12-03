#ifndef COMMON_H
#define COMMON_H
#include "zmq_min.h"
#include <chrono>
#include <string>

inline long long now_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
inline std::string address(int owner, int id) {
    return "ipc:///tmp/oslab_" + std::to_string(owner) + "_" + std::to_string(id);
}
inline void *pair_socket(void *ctx) {
    void *s = zmq_socket(ctx, ZMQ_PAIR);
    int linger = 0, timeout = 200;
    zmq_setsockopt(s, ZMQ_LINGER, &linger, sizeof(linger));
    zmq_setsockopt(s, ZMQ_SNDTIMEO, &timeout, sizeof(timeout));
    return s;
}
inline bool send_text(void *s, const std::string &text) {
    return s && zmq_send(s, text.data(), text.size(), 0) >= 0;
}
inline std::string receive_text(void *s) {
    zmq_msg_t message;
    zmq_msg_init(&message);
    if (zmq_msg_recv(&message, s, 0) < 0) { zmq_msg_close(&message); return ""; }
    std::string text(static_cast<char *>(zmq_msg_data(&message)), zmq_msg_size(&message));
    zmq_msg_close(&message);
    return text;
}
#endif
