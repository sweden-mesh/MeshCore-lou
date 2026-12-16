#pragma once

#include <stdint.h>

// Pure timing and state-transition policy used by MQTTBridge's connection
// maintenance loop. Keeping these decisions independent of Arduino, WiFi, and
// the MQTT client lets host tests exercise the exact production policy with a
// deterministic clock.
namespace MQTTConnectionPolicy {

static const uint32_t kReconnectGuardMs = 15000UL;
// Shortest gap between two first-time slot setups, even when one finishes instantly.
static const uint32_t kFirstSetupMinGapMs = 2000UL;
static const uint32_t kStableResetMs = 120000UL;
// Breaker probe interval in minutes (mqtt.breaker.interval). The floor stays
// above the 5-minute top backoff rung so a tripped slot still retries less often.
static const uint8_t kBreakerProbeMinMinutes = 10;
static const uint8_t kBreakerProbeMaxMinutes = 30;
static const uint8_t kBreakerProbeDefaultMinutes = 30;
static const uint32_t kCircuitBreakerProbeMs = kBreakerProbeDefaultMinutes * 60000UL;
static const uint32_t kRenewalThrottleMs = 60000UL;
static const uint32_t kSlotStaggerMs = 3000UL;
static const uint8_t kMaxFailuresAtMaxBackoff = 3;
static const uint32_t kDefaultJwtLifetimeSecs = 86400UL;
static const uint32_t kMaxJwtStaggerSecs = 300UL;
static const uint32_t kMinimumValidEpoch = 1000000000UL;
static const uint32_t kJwtReconnectSafetyMarginSecs = 60UL;
static const uint32_t kJwtClockThreshold = 1735689600UL; // 2025-01-01 UTC
// A wall clock at or past this instant was set from a real source (NTP or an
// admin); anything earlier is the unset-clock default of a board without a seeded
// clock (VolatileRTCClock and `clock reset`: 1715770351, 15 May 2024), so a delta
// spanning the sync is meaningless. An ESP32 that lost power starts later than this,
// at kPowerOnClockEpoch below: this threshold does not see that clock as unset,
// clockNeverSet() does.
static const uint32_t kSyncedClockEpoch = kJwtClockThreshold;

// Unsigned subtraction is intentionally used: it is the standard millis()
// idiom and remains correct across a single 32-bit counter rollover.
static inline uint32_t elapsedMs(uint32_t now, uint32_t then) {
  return now - then;
}

static inline bool reconnectGuardActive(uint32_t now, uint32_t last_reconnect) {
  return elapsedMs(now, last_reconnect) < kReconnectGuardMs;
}

// First setup (last_attempt == 0) is due immediately. A stamped failure waits
// retry_interval_ms. last_cross_slot_ms == 0 means no handshake was armed, so
// it does not borrow reconnectGuardActive's epoch rule and hold the first slot
// for 15 s of uptime. already_attempted_this_pass is the one-setup budget.
// guard_released lets a first setup past the guard early (firstSetupGuardReleased).
static inline bool deferredSlotSetupDue(uint32_t now, uint32_t last_attempt,
                                        uint32_t retry_interval_ms,
                                        uint32_t last_cross_slot_ms,
                                        bool already_attempted_this_pass,
                                        bool guard_released = false) {
  if (already_attempted_this_pass) return false;
  if (last_cross_slot_ms != 0 && !guard_released &&
      reconnectGuardActive(now, last_cross_slot_ms)) {
    return false;
  }
  if (last_attempt == 0) return true;
  return elapsedMs(now, last_attempt) >= retry_interval_ms;
}

// The armer's handshake is over: it connected or failed and its on-connect work
// ran, or the slot was disabled or lost its client.
static inline bool firstSetupHandshakeDone(bool armer_enabled, bool armer_has_client,
                                           bool armer_attempt_pending,
                                           bool armer_completion_pending) {
  if (!armer_enabled || !armer_has_client) return true;
  return !armer_attempt_pending && !armer_completion_pending;
}

// A first setup may start before the 15 s guard expires when the guard was armed
// by another first setup whose handshake is done, but not within kFirstSetupMinGapMs.
// A first setup never follows a reconnect, renewal, probe or reconfigure early.
static inline bool firstSetupGuardReleased(uint32_t now, uint32_t last_cross_slot_ms,
                                           bool first_attempt, bool armed_by_first_setup,
                                           bool armer_handshake_done) {
  if (!first_attempt || !armed_by_first_setup || !armer_handshake_done) return false;
  return elapsedMs(now, last_cross_slot_ms) >= kFirstSetupMinGapMs;
}

// A reconnect may start before the 15 s guard expires when the handshake that armed it
// (a first setup or another reconnect) is over, but not within kFirstSetupMinGapMs.
// Renewals, reconfigures and breaker probes keep the full guard.
static inline bool reconnectGuardReleased(uint32_t now, uint32_t last_cross_slot_ms,
                                          bool armed_by_handshake, bool armer_handshake_done) {
  if (!armed_by_handshake || !armer_handshake_done) return false;
  return elapsedMs(now, last_cross_slot_ms) >= kFirstSetupMinGapMs;
}

// A reconnect may arm that early release only when the next outcome event is its own:
// no older attempt in flight and no DISCONNECTED still owed by a session closed before it.
static inline bool reconnectArmsEarlyRelease(bool attempt_pending, bool disconnect_owed) {
  return !attempt_pending && !disconnect_owed;
}

// One reconfigure per pass. A request that does not open a connection is not
// held for the handshake guard; a connecting one is, so the caller can arm
// that guard and the next request waits its turn.
static inline bool slotReconfigureDue(bool pending, bool opens_connection,
                                     uint32_t now_ms, uint32_t last_connect_attempt_ms,
                                     bool already_applied_this_pass) {
  if (!pending || already_applied_this_pass) return false;
  if (!opens_connection) return true;
  return !reconnectGuardActive(now_ms, last_connect_attempt_ms);
}

static inline bool stableConnection(uint32_t now, uint32_t connected_at) {
  return connected_at != 0 && elapsedMs(now, connected_at) >= kStableResetMs;
}

static inline uint32_t reconnectBackoffMs(uint8_t reconnect_backoff) {
  static const uint32_t kBackoffMs[] = {
    10000UL, 30000UL, 60000UL, 120000UL, 300000UL
  };
  const uint8_t index = reconnect_backoff < 5 ? reconnect_backoff : 4;
  return kBackoffMs[index];
}

static inline uint32_t reconnectDelayMs(uint8_t reconnect_backoff, uint8_t slot_index) {
  return reconnectBackoffMs(reconnect_backoff) +
         static_cast<uint32_t>(slot_index) * kSlotStaggerMs;
}

static inline bool reconnectDue(uint32_t now, uint32_t last_attempt,
                                uint8_t reconnect_backoff, uint8_t slot_index) {
  return elapsedMs(now, last_attempt) >= reconnectDelayMs(reconnect_backoff, slot_index);
}

struct BackoffAdvance {
  uint8_t reconnect_backoff;
  uint8_t max_backoff_failures;
  bool circuit_breaker_tripped;
  bool should_reconnect;
};

// Advance the ladder immediately before a due reconnect. The first visit to
// the 300-second rung changes level 4 to the saturated marker 5. Three later
// failures at that rung trip the breaker; the third does not launch another
// connection attempt.
static inline BackoffAdvance advanceBackoff(uint8_t reconnect_backoff,
                                            uint8_t max_backoff_failures) {
  BackoffAdvance result = {
    reconnect_backoff, max_backoff_failures, false, true
  };
  if (result.reconnect_backoff < 5) {
    result.reconnect_backoff++;
    return result;
  }

  if (result.max_backoff_failures < UINT8_MAX) {
    result.max_backoff_failures++;
  }
  if (result.max_backoff_failures >= kMaxFailuresAtMaxBackoff) {
    result.circuit_breaker_tripped = true;
    result.should_reconnect = false;
  }
  return result;
}

static inline bool breakerProbeMinutesValid(int32_t minutes) {
  return minutes >= kBreakerProbeMinMinutes && minutes <= kBreakerProbeMaxMinutes;
}

// Parses CLI minutes; rejects non-digits and anything over three digits so a
// huge value cannot wrap into range.
static inline bool parseBreakerProbeMinutes(const char* text, uint8_t* out) {
  if (text == nullptr || out == nullptr || *text == '\0') return false;
  uint32_t value = 0;
  int digits = 0;
  for (const char* p = text; *p; ++p) {
    if (*p < '0' || *p > '9' || ++digits > 3) return false;
    value = value * 10U + static_cast<uint32_t>(*p - '0');
  }
  if (!breakerProbeMinutesValid(static_cast<int32_t>(value))) return false;
  *out = static_cast<uint8_t>(value);
  return true;
}

// Out-of-range stored values fall back to the default interval.
static inline uint32_t breakerProbeMs(uint8_t minutes) {
  return breakerProbeMinutesValid(minutes) ? minutes * 60000UL : kCircuitBreakerProbeMs;
}

static inline bool circuitBreakerProbeDue(uint32_t now, uint32_t last_attempt,
                                          uint32_t probe_ms) {
  return elapsedMs(now, last_attempt) >= probe_ms;
}

// A session lost this close to a link-down edge, on either side, is blamed on the link.
// It covers the 10 s Wi-Fi status poll that delays the edge after the socket has failed.
static const uint32_t kLinkDropAttributionMs = 20000UL;
// A link that stayed up for less than this is flapping, and its drops climb the ladder.
static const uint32_t kLinkFlapFloorMs = 30000UL;
// The link-down edge is polled, so it can trail the real drop by this much.
static const uint32_t kLinkPollSlackMs = 10000UL;

// Decided at the link-down edge, before the bridge closes live clients. A slot whose
// session was up, or ended within kLinkDropAttributionMs of the edge, lost it to the
// link. A slot already down before that (broker trouble) is not excused, and neither
// is any slot when the link itself held for under kLinkFlapFloorMs. The floor is
// measured to the session's end when the slot stamps one; without a usable stamp it
// is measured to the polled edge, which trails the real drop, so slack is added.
// link_up_ms = 0 means the bridge never saw the up edge (link was up at start) and
// counts as held.
static inline bool outageCausedByLink(uint32_t now, uint32_t link_up_ms, bool slot_connected,
                                      uint32_t outage_started_ms) {
  // Trust the outage stamp only inside the current link-up period, at or before now.
  uint32_t link_end = now;
  bool stamped_end = false;
  if (!slot_connected && outage_started_ms != 0 && link_up_ms != 0 &&
      elapsedMs(outage_started_ms, link_up_ms) <= elapsedMs(now, link_up_ms)) {
    link_end = outage_started_ms;
    stamped_end = true;
  }
  const uint32_t required = kLinkFlapFloorMs + (stamped_end ? 0U : kLinkPollSlackMs);
  if (link_up_ms != 0 && elapsedMs(link_end, link_up_ms) < required) return false;
  if (slot_connected) return true;
  if (outage_started_ms == 0) return false;
  // The event task may stamp the disconnect a moment after the bridge read its clock.
  return elapsedMs(now, outage_started_ms) <= kLinkDropAttributionMs ||
         elapsedMs(outage_started_ms, now) <= kLinkDropAttributionMs;
}

// The first reconnect after the link returns always makes a real attempt. An outage
// the link caused holds the ladder where it was; any other outage advances it, but
// the attempt cannot trip the breaker (the next ordinary due attempt can).
static inline BackoffAdvance advanceBackoffForLinkRecovery(uint8_t reconnect_backoff,
                                                           uint8_t max_backoff_failures,
                                                           bool outage_caused_by_link = false) {
  if (outage_caused_by_link) {
    BackoffAdvance held = {reconnect_backoff, max_backoff_failures, false, true};
    return held;
  }
  BackoffAdvance result = advanceBackoff(reconnect_backoff, max_backoff_failures);
  result.circuit_breaker_tripped = false;
  result.should_reconnect = true;
  return result;
}

// Move a disconnected slot's deadline to "due now" after the physical link
// returns. Preserve its earned backoff and breaker state: a normal reconnect
// gets one immediate attempt at its current rung, while a tripped breaker gets
// one immediate probe. Unsigned subtraction keeps this wrap-safe.
static inline uint32_t immediateRetryLastAttempt(uint32_t now,
                                                bool circuit_breaker_tripped,
                                                uint8_t reconnect_backoff,
                                                uint8_t slot_index,
                                                uint32_t probe_ms) {
  const uint32_t delay = circuit_breaker_tripped
      ? probe_ms
      : reconnectDelayMs(reconnect_backoff, slot_index);
  return now - delay;
}

// WiFi station reconnect backoff. The bridge drives its own STA reconnect loop
// separate from the per-slot MQTT reconnects, with a slightly longer first rung
// (15 s vs the slot ladder's 10 s). Extracted from handleWiFiConnection() so the
// ladder and its wrap-safe timing are exercised by host tests instead of a
// second inline copy of the backoff math.
static inline uint32_t wifiReconnectBackoffMs(uint8_t attempt) {
  static const uint32_t kBackoffMs[] = {
    15000UL, 30000UL, 60000UL, 120000UL, 300000UL
  };
  const uint8_t index = attempt < 5 ? attempt : 4;
  return kBackoffMs[index];
}

// A reconnect is due only once the link has been down for the current rung AND
// no attempt has been made within that rung (both measured wrap-safely). This
// mirrors the two-part guard the bridge applied inline.
static inline bool wifiReconnectDue(uint32_t now, uint32_t disconnected_since,
                                    uint32_t last_attempt, uint8_t attempt) {
  const uint32_t delay = wifiReconnectBackoffMs(attempt);
  return elapsedMs(now, disconnected_since) >= delay &&
         elapsedMs(now, last_attempt) >= delay;
}

// The attempt counter climbs to 5 and then saturates; the index clamp in
// wifiReconnectBackoffMs() holds it at the 300 s rung.
static inline uint8_t nextWifiBackoffAttempt(uint8_t attempt) {
  return attempt < 5 ? static_cast<uint8_t>(attempt + 1) : attempt;
}

// Current WiFi outage start (millis), or 0 while associated. handleWiFiConnection()
// applies this on each STA status observation. Reconnect attempts that fire
// while already down must pass connected=false and last_connected=false so the
// start is preserved — WiFi.disconnect() in the backoff ladder is not a new
// outage, and must not become the clock AlertReporter quotes as downtime.
static inline uint32_t wifiCurrentOutageStartMs(uint32_t now, bool connected,
                                                bool last_connected,
                                                uint32_t current_start,
                                                bool initialized) {
  if (!initialized) {
    return connected ? 0U : now;
  }
  if (connected) {
    return last_connected ? current_start : 0U;
  }
  return last_connected ? now : current_start;
}

// Each later slot expires up to five percent of the base lifetime earlier,
// capped at five minutes per slot. Runtime slot indexes are bounded by the
// persisted MQTT slot count; the final clamp also prevents underflow if this
// helper is used with unexpected input.
static inline uint32_t jwtLifetimeSecs(uint32_t base_lifetime, uint8_t slot_index) {
  uint32_t per_slot_stagger = base_lifetime / 20UL;
  if (per_slot_stagger > kMaxJwtStaggerSecs) {
    per_slot_stagger = kMaxJwtStaggerSecs;
  }
  uint64_t stagger = static_cast<uint64_t>(slot_index) * per_slot_stagger;
  if (stagger > base_lifetime) {
    stagger = base_lifetime;
  }
  return base_lifetime - static_cast<uint32_t>(stagger);
}

static inline uint32_t renewalBufferSecs(uint32_t lifetime_secs) {
  uint32_t buffer = lifetime_secs / 10UL;
  if (buffer < 60UL) buffer = 60UL;
  if (buffer > 300UL) buffer = 300UL;
  return buffer;
}

static inline bool tokenNeedsRenewal(bool time_synced, uint32_t current_time,
                                     uint32_t token_expires_at,
                                     uint32_t renewal_buffer_secs) {
  if (!time_synced) {
    return token_expires_at == 0;
  }
  if (token_expires_at < kMinimumValidEpoch) {
    return true;
  }
  if (current_time >= token_expires_at) {
    return true;
  }
  return current_time >= token_expires_at - renewal_buffer_secs;
}

// A reconnect may keep its credentials only when their validity is known to
// outlast the next handshake; uncertainty refreshes them before reconnecting.
// Clearing the renewal buffer is not enough: tokenNeedsRenewal() fires the moment
// remaining reaches it, so reuse must clear it by the handshake margin too, or the
// reused token is renewed — and bounced, on a broker enforcing exp — seconds later.
// Pass 0 for renewal_buffer_secs to gate on the flat margin alone.
static inline bool canReuseJwtForReconnect(bool time_synced, bool has_token,
                                           bool force_mint,
                                           uint32_t current_time,
                                           uint32_t token_expires_at,
                                           uint32_t renewal_buffer_secs) {
  // Saturate rather than wrap: a wrapped floor would silently weaken this gate.
  const uint32_t floor_secs =
      renewal_buffer_secs > UINT32_MAX - kJwtReconnectSafetyMarginSecs
          ? UINT32_MAX
          : renewal_buffer_secs + kJwtReconnectSafetyMarginSecs;
  return time_synced &&
         has_token &&
         !force_mint &&
         token_expires_at >= kMinimumValidEpoch &&
         current_time < token_expires_at &&
         (token_expires_at - current_time) > floor_secs;
}

static inline bool renewalAttemptAllowed(uint32_t now, uint32_t last_attempt) {
  return elapsedMs(now, last_attempt) >= kRenewalThrottleMs;
}

// How far the node's clock can be trusted.
enum class ClockTrust : uint8_t {
  NeverSet,    // the power-on placeholder, or nothing usable
  Unverified,  // plausibly real (kept over a soft reset, a clock chip, set by hand),
               // but no server has confirmed it
  Verified,    // an NTP server answered
};

// What a finished time sync leaves. A server's answer verifies. Without one a usable
// fallback clock is believed but not verified, and a clock no source vouches for stays
// what it was. One answer verifies for good: a later sync that reaches no server (the
// hourly refresh on a flaky link) does not send the node back to its retry schedule.
static inline ClockTrust clockTrustAfterSync(ClockTrust before, bool server_answered,
                                             bool fallback_usable) {
  if (server_answered || before == ClockTrust::Verified) return ClockTrust::Verified;
  return fallback_usable ? ClockTrust::Unverified : before;
}

// A clock set by hand (`time <epoch>`, `clock sync`) is a clock somebody set: good enough
// for a login, confirmed by no server. A verified clock stays verified, and the hourly
// refresh corrects a wrong hand.
static inline ClockTrust clockTrustAfterManualSet(ClockTrust before) {
  return before == ClockTrust::NeverSet ? ClockTrust::Unverified : before;
}

// The time sync keeps asking on its short schedule until a server has answered.
static inline bool clockVerified(ClockTrust trust) { return trust == ClockTrust::Verified; }

// A login token carries the time it was made, and a broker refuses one from the past. A
// clock nobody set is nine months back or more, so a JWT slot waits for a clock; an
// unverified one is good enough to try, and the stale-token pass mends it if a later
// sync moves the clock. The wall clock's value is not asked: the power-on placeholder
// is later than any threshold that could be put here.
static inline bool jwtClockAvailable(ClockTrust trust) {
  return trust != ClockTrust::NeverSet;
}

// Slots are set up once the first time sync has finished, whatever it found: a slot that
// signs in with a password needs no clock, and a JWT slot is held by jwtClockAvailable().
static inline bool slotMayStart(bool uses_jwt, ClockTrust trust) {
  return !uses_jwt || jwtClockAvailable(trust);
}

// How a given MQTT slot fares at bridge setup on this hardware. MQTTBridge's
// setup loop iterates runtime slots in index order and connects the first
// `max_active` *enabled* slots, skipping the rest (each WSS/TLS link needs
// ~40 KB internal heap, so non-PSRAM caps at 2 concurrent, PSRAM at 5). Slots at
// or beyond the runtime array size (`slot_count`, e.g. 3 on non-PSRAM) are never
// iterated at all. Extracted so the CLI can tell the operator, at
// `set mqttN.preset` time, whether a slot will actually come up — and so the
// exact rule is host-tested rather than hand-reasoned (it is easy to conflate
// slot_count with max_active).
enum class SlotActivation : uint8_t {
  Connects,       // enabled and within the concurrent-connection budget
  Disabled,       // slot has no preset ("none") — not attempted
  BeyondArray,    // index >= slot_count: outside the runtime slot array here
  OverActiveCap,  // enabled, but lower-numbered slots already fill the budget
};

// `enabled` must have at least `slot_count` entries; `slot` is 0-based. Mirrors
// the bridge's first-come-by-index activation order exactly.
static inline SlotActivation classifySlotActivation(int slot, const bool* enabled,
                                                    int slot_count, int max_active) {
  if (slot < 0) return SlotActivation::Disabled;
  if (slot >= slot_count) return SlotActivation::BeyondArray;
  if (enabled == nullptr || !enabled[slot]) return SlotActivation::Disabled;
  int rank = 0;  // this slot's position among enabled slots, counting by index
  for (int i = 0; i <= slot; i++) {
    if (enabled[i]) rank++;
  }
  return (rank <= max_active) ? SlotActivation::Connects
                              : SlotActivation::OverActiveCap;
}

// What to do with a slot whose token a clock correction just proved stale. Four
// outcomes, because esp-mqtt accepts a reconnect request only from
// MQTT_STATE_WAIT_RECONNECT: asking a live client to reconnect is refused and
// leaves it running on the stale token, so a live session has to have its
// transport closed first — and that costs a handshake, which is only worth
// spending where the broker actually enforces exp.
enum class StaleTokenAction : uint8_t {
  Defer,      // no fresh credentials — leave the slot to the backoff ladder
  Reconnect,  // client is down: start it, or wake one that is waiting
  Bounce,     // live session the broker will reject: close the transport, then reconnect
  KeepAlive,  // live session the broker tolerates: stage credentials, keep the handshake
};

// A failed mint yields Defer even when the slot is down: reconnecting then would
// re-present the credentials the correction just invalidated. Minting fails for
// recoverable reasons (allocation pressure), and the ladder retries.
static inline StaleTokenAction classifyStaleToken(bool minted, bool connected,
                                                  bool broker_enforces_exp) {
  if (!minted) return StaleTokenAction::Defer;
  if (!connected) return StaleTokenAction::Reconnect;
  return broker_enforces_exp ? StaleTokenAction::Bounce : StaleTokenAction::KeepAlive;
}

// A renewal or corrected-clock bounce keeps the full guard and the one-handshake-per-pass budget.
static inline bool bounceHandshakeAllowed(bool handshake_this_pass, uint32_t now,
                                          uint32_t last_cross_slot_ms) {
  return !handshake_this_pass && !reconnectGuardActive(now, last_cross_slot_ms);
}

// A renewal opens a handshake when the broker will act on the old token's exp, or no session is live.
static inline bool renewalBounceNeeded(bool old_token_imminent, bool broker_enforces_exp,
                                       bool connected) {
  return (old_token_imminent && broker_enforces_exp) || !connected;
}

enum class RenewalStep : uint8_t {
  None,      // not due, or throttled
  Wait,      // bounce needed but the guard is busy: touch nothing, retry next pass
  Renew,     // mint and stage; the live session keeps running
  Bounce,    // mint, close the session, reconnect, arm the guard
};

// Wait is decided before minting or disconnecting, so a waiting slot keeps its live session.
static inline RenewalStep renewalStep(bool due, bool attempt_allowed, bool bounce_needed,
                                      bool handshake_allowed) {
  if (!due || !attempt_allowed) return RenewalStep::None;
  if (!bounce_needed) return RenewalStep::Renew;
  return handshake_allowed ? RenewalStep::Bounce : RenewalStep::Wait;
}

// While another slot's renewal or owed bounce waits, ordinary reconnects and probes stand
// aside, so it takes the next idle guard window instead of losing it to a retry loop.
static inline bool yieldsToWaitingBounce(uint8_t waiting_mask, int slot_index) {
  return (waiting_mask & ~(1U << slot_index)) != 0;
}

// The staged corrected-clock token must outlast the handshake and stay clear of the renewal
// buffer, or the dispatch would present expired credentials or be followed by a second bounce.
static inline bool owedDispatchNeedsMint(bool time_synced, bool has_token, uint32_t current_time,
                                         uint32_t staged_expires_at,
                                         uint32_t renewal_buffer_secs) {
  return !canReuseJwtForReconnect(time_synced, has_token, false, current_time,
                                  staged_expires_at, renewal_buffer_secs);
}

enum class OwedBounceStep : uint8_t {
  Settled,    // nothing to open: the fresh token is in use, or the broker tolerates the old one
  Wait,       // guard busy: leave the session alone
  Reconnect,  // client is down: start it, or wake one that is waiting
  Bounce,     // live session the broker will reject: close it, then reconnect
};

// A slot owed a corrected-clock bounce takes its turn through the guard like a renewal.
static inline OwedBounceStep owedBounceStep(bool fresh_token_applied, bool connected,
                                            bool broker_enforces_exp, bool handshake_allowed) {
  if (fresh_token_applied) return OwedBounceStep::Settled;
  const StaleTokenAction action = classifyStaleToken(true, connected, broker_enforces_exp);
  if (action == StaleTokenAction::KeepAlive) return OwedBounceStep::Settled;
  if (!handshake_allowed) return OwedBounceStep::Wait;
  return action == StaleTokenAction::Reconnect ? OwedBounceStep::Reconnect
                                               : OwedBounceStep::Bounce;
}

// Which clock to fall back on when no NTP server answered.
enum class ClockSource : uint8_t {
  None,    // nothing plausible to work from — stay unsynced
  System,  // libc already holds a usable time
  Rtc,     // libc does not, but the RTC does
};

// What ESP32RTCClock::begin() stamps into libc when a reset left no time to restore:
// RTC_TIME_MIN in ESP32Board.h (1 Mar 2026). MQTTBridge.cpp static_asserts that the two
// agree. A board without that seeding passes its own baseline, or 0 for none.
static const uint32_t kPowerOnClockEpoch = 1772323200UL;
// Slack between the baseline and a reading of the clock: the seconds before the uptime
// counter starts, and the gap between the last reading kept across a soft reset and the
// reset itself. A clock that was set is months past the baseline, so this costs nothing.
static const uint32_t kClockNeverSetMarginSecs = 120UL;

// A clock that reads no later than the baseline plus the time since boot is the power-on
// placeholder counting up, not a time anybody set. `baseline` is the placeholder, or a
// later reading of the same never-set clock that a soft reset carried over (the reset
// restores the clock, so the placeholder alone would then look like a set clock).
static inline bool clockNeverSet(uint32_t clock_time, uint32_t baseline, uint32_t uptime_secs) {
  const uint64_t latest_unset = (uint64_t)baseline + uptime_secs + kClockNeverSetMarginSecs;
  return (uint64_t)clock_time <= latest_unset;
}

// The baseline clockNeverSet() takes on an ESP32. `marked_unset` is the mark the board
// leaves beside its backup of the clock when it seeds the placeholder and takes away when
// the clock is set; a soft reset keeps both. `kept` is that backup, the clock's last
// reading, so the uptime that goes with this baseline is 0. A clock that was set has no
// baseline, and no reading of it is a placeholder.
static inline uint32_t neverSetClockBaseline(bool marked_unset, bool kept_valid, uint32_t kept) {
  if (!marked_unset) return 0;
  return kept_valid && kept > kPowerOnClockEpoch ? kept : kPowerOnClockEpoch;
}

// System first: a clock SNTP set recently outranks an RTC that may have drifted.
// The RTC matters on a cold boot, where ESP32RTCClock::begin() seeds libc with the
// power-on placeholder (kPowerOnClockEpoch) while a detected chip already holds real time.
// The placeholder is past min_valid_epoch, so the floor alone would take it for a clock:
// a reading that clockNeverSet() is no source at all, and that goes for rtc_time too,
// which on a board without a chip is the same system clock read again. Never while
// validating a server: that asks whether a specific host answers, and no clock can
// answer it. Pass rtc_time 0 when the board has no clock to consult.
static inline ClockSource chooseFallbackClock(bool validating_server, uint32_t system_time,
                                              uint32_t rtc_time, uint32_t min_valid_epoch,
                                              uint32_t never_set_baseline, uint32_t uptime_secs) {
  if (validating_server) return ClockSource::None;
  if (system_time >= min_valid_epoch &&
      !clockNeverSet(system_time, never_set_baseline, uptime_secs)) {
    return ClockSource::System;
  }
  if (rtc_time >= min_valid_epoch && !clockNeverSet(rtc_time, never_set_baseline, uptime_secs)) {
    return ClockSource::Rtc;
  }
  return ClockSource::None;
}

// Whether a time the sync accepted is written to the clocks. A server's answer is, and a
// chip's reading is copied into libc. The system clock taken as its own fallback already
// holds that time: it is written once, when the node first gets a clock, so that a clock
// chip receives it, and never again. Each write drops the fraction of a second, and over
// the retries that go on until a server answers that would be a clock running slow.
static inline bool acceptedClockNeedsWriting(bool server_answered, ClockSource fallback,
                                             ClockTrust before) {
  return server_answered || fallback == ClockSource::Rtc || before == ClockTrust::NeverSet;
}

// A refused login asks for a time sync: a token minted from a wrong clock is refused as
// expired or not yet valid, and the broker's refusal is the only word of it the node gets.
// One slot's run of refusals with no connection between them is a streak.
struct RefusalResyncState {
  uint8_t refused;      // refusals in this streak, saturating
  bool synced;          // a sync was asked for in this streak
  uint8_t synced_step;  // the reconnect backoff step it was asked at
};

// Several slots refused in the same minute share one sync.
static const uint32_t kRefusalResyncMinGapSecs = 60UL;

static inline void refusalStreakNote(RefusalResyncState& st) {
  if (st.refused < 0xFF) st.refused++;
}

static inline void refusalStreakEnded(RefusalResyncState& st) {
  st.refused = 0;
  st.synced = false;
  st.synced_step = 0;
}

// Not one sync per attempt. A clock no server has confirmed is asked about once per
// backoff step of the streak; a verified clock once per streak, because the broker may
// still be right (a server answered long ago and the clock has since been set wrong).
// `secs_since_forced` is the time since the last sync a refusal asked for, on any slot;
// pass UINT32_MAX when there has been none.
static inline bool refusalResyncDue(const RefusalResyncState& st, uint8_t backoff_step,
                                    bool clock_verified, uint32_t secs_since_forced) {
  if (st.refused == 0) return false;
  if (secs_since_forced < kRefusalResyncMinGapSecs) return false;
  if (!st.synced) return true;
  if (clock_verified) return false;
  return backoff_step != st.synced_step;
}

static inline void refusalResyncTaken(RefusalResyncState& st, uint8_t backoff_step) {
  st.synced = true;
  st.synced_step = backoff_step;
}

} // namespace MQTTConnectionPolicy
