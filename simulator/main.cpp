#include "dualmesh/messaging.hpp"
#include "dualmesh/inbox.hpp"
#include <iostream>
using namespace dualmesh;
class SimProtocol final : public IProtocol {
public:
    // Explicit synthetic admission: this adapter cannot emit RF.
    std::uint32_t tx_epoch() const noexcept override { return 1; }
    Error admit_tx(const Message&) noexcept override { return Error::none; }

    Network n_;
    bool running_{};

public:
    explicit SimProtocol(Network n) : n_(n) {}
    Network network() const noexcept override { return n_; }
    bool start() noexcept override { return running_ = true; }
    bool stop() noexcept override {
        running_ = false;
        return true;
    }
    ServiceState service(DecodedMessage&) noexcept override {
        return ServiceState::idle;
    }  // synthetic adapter
    Error submit(const Message& m) noexcept override {
        if (!running_) return Error::offline;
        std::cout << (n_ == Network::meshcore ? "MeshCore" : "Meshtastic") << " [simulated] "
                  << m.destination.view() << ": " << m.text.view() << '\n';
        return Error::none;
    }
};
int main() {
    SimProtocol mt(Network::meshtastic), mc(Network::meshcore);
    MessagingService service(mt, mc);
    Outcome out{};
    if (service.enqueue(Network::meshtastic, "demo-channel", "Hello Meshtastic").error !=
            Error::none ||
        service.enqueue(Network::meshcore, "demo-channel", "Hello MeshCore").error != Error::none)
        return 1;
    for (auto n : {Network::meshtastic, Network::meshcore}) {
        if (service.activate(n) != Error::none || !service.pump(out)) return 2;
    }
    Inbox inbox;
    IncomingMessage incoming{};
    if (inbox.receive(Network::meshcore, "demo-peer", "Simulated reply") == Error::none &&
        inbox.pop(incoming))
        std::cout << "[simulated incoming] " << incoming.sender.view() << ": "
                  << incoming.text.view() << '\n';
    else
        return 3;
    if (service.shutdown() != Error::none) return 4;
    std::cout << "No radio transmissions performed.\n";
}
