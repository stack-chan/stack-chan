#pragma once
#include "local_peer/peer.hpp"
#include <memory>
namespace stackchan::peer {
class Endpoint : public Radio {
  public:
    Session session{*this};
    virtual int start(const sc_peer_open&) = 0;
};
std::unique_ptr<Endpoint> makeBleEndpoint();
} // namespace stackchan::peer
