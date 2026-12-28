#include "broker_link.h"

namespace fan {

BrokerLink::Action BrokerLink::update(bool wifiUp, bool hasBroker, uint32_t now) {
  if (wifiUp != wifiUp_) {
    wifiUp_ = wifiUp;
    quietSince_ = now;
    if (wifiUp) {  // the network is back: do not sit out a long wait
      down_.reset();
      retry_.reset();
      wait_ = 0;
    }
  }

  if (state_ == State::kSession) {
    if (wifiUp) quietSince_ = now;
    return Action::kNone;  // a dead session is ended by the MQTT keepalive
  }
  if (state_ != State::kWaiting && now - startedAt_ >= kAttemptMs) {
    fail(Failure::kNoAnswer, now);
    return Action::kAbort;
  }
  if (state_ == State::kFound) {
    state_ = State::kConnecting;
    return Action::kConnect;
  }
  if (state_ != State::kWaiting) return Action::kNone;

  // Without a broker nothing is ever asked, so silence means nothing.
  Backoff& patience = wifiUp ? deaf_ : down_;
  if (wifiUp && !hasBroker) quietSince_ = now;
  if (now - quietSince_ >= patience.current()) {
    quietSince_ = now;
    patience.grow();
    return Action::kResetWifi;
  }

  if (!wifiUp || !hasBroker || now - waitFrom_ < wait_) return Action::kNone;
  state_ = State::kLookingUp;
  startedAt_ = now;
  return Action::kLookUp;
}

void BrokerLink::lookedUp(uint32_t address, uint32_t now) {
  if (state_ != State::kLookingUp) return;
  if (address == 0) address = lastGood_;
  if (address == 0) {
    fail(Failure::kNameNotFound, now);
    return;
  }
  address_ = address;
  state_ = State::kFound;
}

void BrokerLink::accepted(uint32_t now) {
  if (state_ != State::kConnecting) return;
  state_ = State::kSession;
  failure_ = Failure::kNone;
  lastGood_ = address_;
  quietSince_ = now;
  retry_.reset();
  deaf_.reset();
}

void BrokerLink::closed(uint32_t now) {
  if (state_ != State::kConnecting && state_ != State::kSession) return;
  if (state_ == State::kConnecting) {
    // Somebody answered, if only to refuse: the network works.
    quietSince_ = now;
    deaf_.reset();
  }
  fail(Failure::kRefused, now);
}

void BrokerLink::restart() {
  state_ = State::kWaiting;
  failure_ = Failure::kNone;
  address_ = lastGood_ = 0;
  retry_.reset();
  wait_ = 0;
}

void BrokerLink::fail(Failure failure, uint32_t now) {
  state_ = State::kWaiting;
  failure_ = failure;
  waitFrom_ = now;
  wait_ = retry_.current();
  retry_.grow();
}

}  // namespace fan
