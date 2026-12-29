#pragma once

#include <deque>
#include <map>
#include <string>

#include "config.hpp"
#include "faceid/ipc.hpp"
#include "faceid/store.hpp"

namespace faceid {

class RequestHandler {
public:
    explicit RequestHandler(DaemonConfig config);
    void handle(ipc::Connection& client, ipc::Peer peer, bool kde);

private:
    proto::Message authenticate(const proto::Message& request, ipc::Peer peer);
    proto::Message enroll(ipc::Connection& client, const std::string& user,
                          const std::string& label);
    proto::Message list(const std::string& user) const;
    proto::Message remove(const std::string& user, const std::string& label) const;

    DaemonConfig config_;
    VisionModels models_;
    store::TemplateStore store_;
    std::map<std::string, std::deque<ipc::Deadline>, std::less<>> failures_;
};

}  // namespace faceid
