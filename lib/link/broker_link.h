// Hardware-free reconnection logic: when to look the broker up, connect, give up on an
// attempt and reset the Wi-Fi. It never gives up and knows nothing about the relays.
// Why it works like this: docs/decisions.md, "Reconnection".
#pragma once
#include <stdint.h>

namespace fan {

constexpr uint32_t kRetryFirstMs = 5000;
constexpr uint32_t kRetryMaxMs = 60000;
// Whole attempt: name lookup (up to 7 s for a .local name), TCP and the MQTT handshake.
constexpr uint32_t kAttemptMs = 20000;
// Wi-Fi down for this long: the SDK's own retry may be stuck.
constexpr uint32_t kWifiDownFirstMs = 60000;
constexpr uint32_t kWifiDownMaxMs = 600000;
// Wi-Fi up, yet nothing on the network answered for this long.
constexpr uint32_t kDeafFirstMs = 600000;
constexpr uint32_t kDeafMaxMs = 3600000;

// Doubles from first to max.
class Backoff {
 public:
  constexpr Backoff(uint32_t first, uint32_t max) : first_(first), max_(max), current_(first) {}
  uint32_t current() const { return current_; }
  void grow() { current_ = current_ > max_ / 2 ? max_ : current_ * 2; }
  void reset() { current_ = first_; }

 private:
  uint32_t first_;
  uint32_t max_;
  uint32_t current_;
};

class BrokerLink {
 public:
  enum class Action {
    kNone,
    kLookUp,    // turn the saved host into an address, then call lookedUp()
    kConnect,   // connect to address(), then call accepted() or closed()
    kAbort,     // drop whatever the attempt left open
    kResetWifi  // disconnect from the Wi-Fi and join it again
  };
  enum class Failure { kNone, kNameNotFound, kNoAnswer, kRefused };

  // Call every loop, with the same clock as the calls below. At most one attempt is ever open.
  Action update(bool wifiUp, bool hasBroker, uint32_t now);

  // Address in network order; 0 means the name was not found. Then the last address that
  // had a session is used, if any.
  void lookedUp(uint32_t address, uint32_t now);
  void accepted(uint32_t now);  // the broker accepted the session
  void closed(uint32_t now);    // the attempt or the session ended
  // Call instead of update() while the network is busy with something else (the portal).
  void hold(uint32_t now) { quietSince_ = now; }
  // The broker settings changed: start over right away. The caller drops the connection.
  void restart();

  uint32_t address() const { return address_; }
  bool inSession() const { return state_ == State::kSession; }
  // Why the last attempt failed. kNone while in session or before the first failure.
  Failure failure() const { return failure_; }

 private:
  enum class State { kWaiting, kLookingUp, kFound, kConnecting, kSession };

  void fail(Failure failure, uint32_t now);

  State state_ = State::kWaiting;
  Failure failure_ = Failure::kNone;
  uint32_t address_ = 0;
  uint32_t lastGood_ = 0;
  uint32_t startedAt_ = 0;
  uint32_t waitFrom_ = 0;
  uint32_t wait_ = 0;
  bool wifiUp_ = false;
  uint32_t quietSince_ = 0;
  Backoff retry_{kRetryFirstMs, kRetryMaxMs};
  Backoff down_{kWifiDownFirstMs, kWifiDownMaxMs};
  Backoff deaf_{kDeafFirstMs, kDeafMaxMs};
};

}  // namespace fan
