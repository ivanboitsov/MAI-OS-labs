#ifndef LAB57_MESSAGING_H
#define LAB57_MESSAGING_H

#include <cerrno>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <zmq.h>

inline std::runtime_error messaging_error(const char* operation)
{
    return std::runtime_error(std::string(operation) + ": " + zmq_strerror(zmq_errno()));
}

class Messaging {
    struct EndContext {
        void operator()(void* context) const { zmq_ctx_term(context); }
    };
    struct CloseSocket {
        void operator()(void* socket) const { zmq_close(socket); }
    };
    using Socket = std::unique_ptr<void, CloseSocket>;

    std::string directory_;
    std::unique_ptr<void, EndContext> context_{zmq_ctx_new()};
    Socket inbox_;
    std::map<std::string, Socket> outboxes_;

    std::string address(const std::string& node) const
    {
        return "ipc://" + directory_ + "/" + node;
    }

    Socket socket(int type)
    {
        Socket result(zmq_socket(context_.get(), type));
        if (!result) {
            throw messaging_error("zmq_socket");
        }
        const int linger = 0;
        if (zmq_setsockopt(result.get(), ZMQ_LINGER, &linger, sizeof(linger)) == -1) {
            throw messaging_error("ZMQ_LINGER");
        }
        return result;
    }

public:
    Messaging(std::string directory, const std::string& self)
        : directory_(std::move(directory))
    {
        if (!context_) {
            throw messaging_error("zmq_ctx_new");
        }
        inbox_ = socket(ZMQ_PULL);
        if (zmq_bind(inbox_.get(), address(self).c_str()) == -1) {
            throw messaging_error("zmq_bind");
        }
    }

    void* inbox() const { return inbox_.get(); }

    bool send(const std::string& peer, const std::string& message)
    {
        auto entry = outboxes_.find(peer);
        if (entry == outboxes_.end()) {
            auto outgoing = socket(ZMQ_PUSH);
            if (zmq_connect(outgoing.get(), address(peer).c_str()) == -1) {
                throw messaging_error("zmq_connect");
            }
            entry = outboxes_.emplace(peer, std::move(outgoing)).first;
        }
        int sent;
        do {
            sent = zmq_send(entry->second.get(), message.data(), message.size(), ZMQ_DONTWAIT);
        } while (sent == -1 && zmq_errno() == EINTR);
        if (sent == -1 && zmq_errno() != EAGAIN) {
            throw messaging_error("zmq_send");
        }
        return sent != -1;
    }

    std::string receive()
    {
        zmq_msg_t message;
        if (zmq_msg_init(&message) == -1) {
            throw messaging_error("zmq_msg_init");
        }
        struct MessageGuard {
            zmq_msg_t* message;
            ~MessageGuard() { zmq_msg_close(message); }
        } guard{&message};
        int received;
        do {
            received = zmq_msg_recv(&message, inbox_.get(), 0);
        } while (received == -1 && zmq_errno() == EINTR);
        if (received == -1) {
            throw messaging_error("zmq_msg_recv");
        }
        return {static_cast<const char*>(zmq_msg_data(&message)), zmq_msg_size(&message)};
    }
};

inline std::string node_address(int id)
{
    return "node-" + std::to_string(id);
}

#endif
