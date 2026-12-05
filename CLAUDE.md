# soupbintcp

A C++ implementation of the SoupBinTCP protocol, built on Asio.

## Structure

```
include/bc/soup/          - shared types, socket, connection state
include/bc/soup/client/   - client-side public API
include/bc/soup/server/   - server-side public API
src/client/               - client implementation
src/server/               - server implementation
example/                  - example client and server programs
```

## Key shared components

- `Connection_state` — pure state machine (no side effects) tracking `State` and `reason_`. Used by both client and server `Tcp_connection`. Default-constructs to `State::connecting`; the server uses the parameterized constructor (`State::connected`) since it's born post-accept. Functions: `set_state` (free transitions), `initiate_disconnect` (state → disconnecting), `disconnect` (state → disconnected). The disconnect variants return whether the state changed; callers handle socket close and callbacks. **The first reason set wins** — `initiate_disconnect` stamps `reason_` unconditionally, while `disconnect` only assigns when it is still `none`. So a reason stamped up front survives whatever the connection observes later.
- `Socket` — wraps Asio TCP socket, calls back into a `Socket::Handler`. Tracks pending async ops (`connect_pending_`, `read_pending_`, `write_pending_`) and signals `closed()` on the Handler once all ops have drained after `close()`. Async ops are no-ops when `closing_` is set. Outgoing packets queue in `write_packets_` (a `std::list`), capped at `write_packets_limit_` — user-controlled via `Acceptor`/`Client`'s `set_write_packets_limit` (default 100). Two write entry points: `async_write` (returns `write_buffer_full` at `size >= write_packets_limit_`) and `async_write_guaranteed` (bypasses the cap, always queues, still a no-op when `closing_`). In `async_write`, the `>=` rather than `==` is required, not defensive — `async_write_guaranteed` can push the queue past the cap. See [Login-flow delivery guarantee](#login-flow-delivery-guarantee).
- `Heartbeat_timer` — periodic timer. Owns its own `asio::steady_timer`. Signals `heartbeat_send_due` (no traffic this period), `heartbeat_receive_timeout` (no peer activity for the timeout window), `heartbeat_timer_error`, and `heartbeat_timer_stopped` (drain signal, posted after `stop()` so the holder can safely destroy). Tracks `send_count_`/`receive_count_`; the caller increments per packet-type rules from `Tcp_connection`'s `send_packet` and per-packet `process_*` handlers.
- `Login_timer` — one-shot timer. Owns its own `asio::steady_timer`. Single timeout configured at construction. Handler callbacks: `login_timer_error`, `login_timer_expired`, `login_timer_stopped` (drain signal, same contract as the heartbeat one).
- `Reconnect_timer` — one-shot per arm, re-armable (delay passed per `start()` rather than fixed at construction). Owns its own `asio::steady_timer`. Handler callbacks: `reconnect_timer_error`, `reconnect_timer_expired`. **No `*_stopped` drain signal** — the holder (`Connection`) isn't destroyed mid-life, so per-class drain coordination isn't needed; pending `async_wait` lambdas drain via the io thread join (per `Io_context_runner`). Each arm bumps `epoch_` and stamps its completion lambda; stale completions from prior arms are filtered before reaching `on_expiry` — protects against cross-arm leakage when `stop()` followed by `start()` races the completion queue.
- `types.h` — shared enums: `Disconnect_reason`, `Packet_error`, `Write_error`. `Disconnect_reason::none` and similar `none` enumerators serve as sentinels (no value / success), avoiding `std::optional`.
- `error.h` — `Error`, the project's single `std::error_code`-integrated enumeration (the only error type with a category, `soup_category()`), kept separate from the plain enums in `types.h`. See [Error category](#error-category).
- `rw_packets.h` — `Buffer`, `Read_packet`, `Write_packet`: the byte storage behind every packet read from or written to the socket. See [Packets](#packets).

## Error category

`Error` (in `error.h`) is the project's only `std::error_code`-backed enumeration — the sole error type carrying a `std::error_category` (`soup_category()`, name `"soup"`). The plain enums in `types.h` are handler/internal enums with no category. `Error` lives in its own header because it carries the `std::is_error_code_enum` specialization and the category.

- **Code enum, not condition enum.** `is_error_code_enum<Error>` is specialized; `is_error_condition_enum` is not. `Error` therefore converts *implicitly* to `std::error_code`. Enumerators start at 1 — value 0 is reserved for "no error".
- **Generic name kept deliberately.** `Error` rather than `Config_error`: the `bc::soup` namespace already supplies context, and it's the sole code enum. Revisit only if a second category is ever added — at which point name *that* one specifically and reconsider `Error`. `Error_code` would mislabel the enum as the `std::error_code` wrapper rather than its payload — and collide with it. `soup_category()` / `"soup"` follow the std convention (`<domain>_category()`, single word); a second category could move the names to a dotted form (`"soup.config"`, …).
- **Membership.** All `Error` values are configuration errors — raised while configuring or starting a client/server, not during live operation. Three kinds: *validation* (`username_too_long`/`invalid_username` and the password/session equivalents — a malformed value), *collision* (`endpoint_in_use`, `username_in_use` — a well-formed key already in use), and *precondition* (`handler_not_set` — `start()` called before setup is complete).
- **`default_error_condition` maps to `std::errc` only on a genuine semantic match.** Validation errors → `invalid_argument`; `endpoint_in_use` → `address_in_use`. `username_in_use` and `handler_not_set` have no honest portable equivalent, so they map to themselves in the soup category. Consequence: the catch-all for "any soup configuration error" is `ec.category() == soup_category()`.
- **Validators.** `validate_username` / `validate_password` / `validate_session` (in `validate.h`) return `std::error_code` carrying `Error` (size → `*_too_long`, character set → `invalid_*`, else `{}`). Size is checked before character set, so an over-long *and* malformed input reports `*_too_long`.

## Packets

`Buffer` owns a heap byte array and its size. `Read_packet` holds an incoming packet as a fixed header array plus a `Buffer` payload sized from that header. `Write_packet` holds an outgoing packet as a single `Buffer` — header and payload together — so the socket writes it in one piece.

- **Write payloads are zero-initialized; read payloads are not.** `Buffer(size)` value-initializes its bytes; `Buffer(size, Buffer::for_overwrite)` skips that. A `Write_packet` payload is filled by the user, so any bytes left unwritten go out as zeros rather than leftover heap contents. A `Read_packet` payload is filled in full by the socket read before the packet is handed to the handler, so zeroing it would be wasted work.
- **A moved-from packet is left in its default-constructed state** — called *empty* here and in the tests: no storage, and for `Read_packet` a zeroed header. That is distinct from an empty *payload*: `Write_packet(type)` is a complete packet whose payload has size 0. `Buffer`, `Read_packet` and `Write_packet` promise this rather than the standard's valid-but-unspecified state. `Buffer` and `Read_packet` write their moves by hand for this, since a defaulted move copies scalars and arrays rather than resetting them; `Write_packet` holds only a `Buffer`, so its defaulted move inherits the guarantee. Self-move assignment leaves the object unchanged.
- **An empty `Write_packet` supports only its buffer-derived calls.** `data()` returns null — the test for an empty packet — and `payload_capacity()` returns 0; destruction, moves and `clone()` work too. Everything tied to the header — `packet_type()`, `packet_size()`, `payload_size()`, `size()`, `payload_data()`, `resize_payload()` — has not-empty as a precondition, checked by `assert` only: the header bytes don't exist, so a release build reads or writes through null. `Read_packet` has no such split: its header is a separate array, so every call is defined on an empty packet.
- **An oversized `Write_packet` payload aborts.** The constructors (and so `Message`'s) check the payload size against `max_payload_size` before allocating, and call `std::abort()` if it's over. The check is always on, not an `assert`: carrying on would write a wrapped Packet Length into the header, so the receiver gets a truncated message that looks valid; near `SIZE_MAX` the header-plus-payload size itself wraps, the allocation comes out tiny, and the header and payload writes overflow the heap. `resize_payload()` needs no check: a size above the capacity is `no_capacity`, and the capacity never exceeds the maximum.
- **A `Message` adopting a packet of the wrong type aborts.** `Basic_message(Write_packet&&)` takes over an existing packet — the send path uses it to hand the packet back after a failed send — and calls `std::abort()` if the packet's type isn't the message's. An empty packet is fine and gives an empty `Message`, which is what a successful send hands back. The check is always on: carrying on would send the payload under the wrong packet type. The receiver rejects most types — `invalid_message_type`, or `incorrect_length` for a control packet — and drops the connection; a debug type is accepted and passed to the debug callback as text, so the message is lost with no error. A server's `Port` would also have given the message a sequence number.

## Client side

Hierarchy: `Client` → `Connection` → `Tcp_connection`

- `Client` — owns a list of `Connection` objects. Designed for **one logical connection with redundant physical connections** — multiple connections exist for redundancy, not for independent sessions. Packets already received by one connection are dropped by others. If multiple independent sessions are needed, users create multiple `Client` instances.
- `Connection` — represents one physical TCP connection. Holds credentials (username, password, session), its own `next_sequence_number_`, owns a `Tcp_connection`, and drives automatic reconnect via a `Reconnect_timer` member (inherits `Reconnect_timer::Handler`). Sits between `Client` and `Tcp_connection` in the call chain.
- `Tcp_connection` — handles raw packet I/O, processes login/data packets, delegates up through `Connection` to `Client`.
- `Client_handler` — all callbacks pure virtual; user must implement all.

## Server side

Hierarchy: `Server` → `Acceptor` → `Port` → `Tcp_connection`

- `Server` — owns a list of `Acceptor` objects. Holds the session string (one session per server, shared across all acceptors). Thread-safe calls use `asio::post`.
- `Acceptor` — listens on one endpoint, owns a list of `Port` and `Tcp_connection` objects. Handles accept callbacks.
- `Port` — represents one logical user/session slot (identified by username). Owns the connection pointer and state flags (e.g. `has_session_ended_`). Multiple physical connections can log into the same port (previous connection is logged out on new login).
- `Tcp_connection` — handles raw packet I/O for one accepted socket, delegates up through `Port` to `Acceptor`.

## Connection model asymmetry

| | Client | Server |
|---|---|---|
| Session scope | Per `Connection` | Per `Server` |
| Logical connections | One (redundant physicals) | One `Port` per username |
| Multiple sessions | Create multiple `Client` instances | Not applicable |

## Send message overloads

`Client`, `Connection` and `Port` each have two `send_message` forms. They differ in who owns the bytes.

- **`send_message(data, size)` copies.** The caller keeps its buffer and the library builds a packet from it. It returns a `Write_error`; on failure the caller still has the bytes.
- **`send_message(Message&&)` hands the message over.** The caller builds the packet in place, with no copy, and gives it up. It returns a `Send_result`, holding a `Write_error` and the `Message`. The message comes back on failure, so the caller can retry or keep it, and empty on success.
- **Every layer hands the packet back.** Each internal `send_packet`, and `Socket::async_write`, returns a `Write_result`, holding a `Write_error` and the `Write_packet`; only the public layer turns it back into a `Message`. Ownership passes explicitly at each step, so the packet comes back from whichever layer fails.
- **`Send_result` and `Write_result` are `[[nodiscard]]` types**, so every function returning one is `nodiscard` without marking it.

## Send message (client)

- `Client::send_message` sends to **all** connections. Returns `Write_error::none` if any connection succeeds.
- `Write_error` priority when all connections fail: `none` > `write_buffer_full` > `not_logged_in` > `disconnected`. `write_buffer_full` is transient (retry); others indicate the connection cannot currently be used.
- **The message comes back only when every connection fails.** A send that reaches any connection is a success, so the message comes back empty, even when other connections failed. When all fail, one copy of the message comes back.
- `Write_packet` copy constructor is deleted to prevent accidental copies. The named `clone()` helper performs the explicit copy needed when sending to multiple connections — `Write_packet::clone` delegates to `Buffer::clone`, a faithful single-`memcpy` duplicate of the full backing buffer (header, payload, and any spare capacity). Fidelity lives on `Buffer`, where the `null ⟹ size 0` invariant is, keeping `Write_packet::clone` a trivial correct-by-construction delegation; `Buffer` likewise deletes its copy constructor, with `clone()` as its named explicit-copy sibling. A shrink-to-fit `trim` is left as a separate operation if ever needed, called before `clone`.
- `Client` dispatches to `send_one`, `send_two`, or `send_multiple` based on connection count. `send_one` and `send_two` are fast paths for the common cases (1 or 2 redundant connections).

## Send argument validation

Every send entry point validates its input before sending, and the order depends on what arrives. Raw bytes — `send_message(data, size)` and `send_debug` — are checked **empty, then null, then too big**, before the packet is built; `send_debug` takes a `std::string_view` and so has no null check. A `Message` arrives with its packet already built, so `send_message(Message&&)` checks **null, then empty**.

- **Argument validation sits where the packet is constructed.** `Client`/`Connection`/`Port::send_message(data, size)` and `Tcp_connection::send_debug_packet` each build their own `Write_packet`, and validate before doing so.
- **Each `send_message` order lives in one function.** `detail::validate_payload` holds the `(data, size)` order and `detail::validate_packet` the `(Message&&)` order, so `Client`, `Connection` and `Port` share them and unit tests pin them. `send_debug_packet` keeps its two checks inline: empty and too big can't both hold, so their order can't change the result.
- **Zero-length data messages are unsupported.** The protocol sets no minimum Packet Length, but describes a data packet as an *envelope* that "carries a single higher-level protocol message". An empty payload carries no message, so there is nothing to envelop — `send_message` rejects it rather than putting an empty envelope on the wire, which is why `empty_payload` exists.
- **The protocol does not define a maximum payload length.** The `max_payload_size` ceiling is structural, not normative: 65534 is simply the largest payload the Two Byte Packet Length can express alongside the Packet Type byte. `payload_too_big` enforces it at the send boundary, so a caller gets an error code; the `Write_packet` constructor's abort is the backstop for code that builds a packet directly.
- **`empty_payload` precedes `null_buffer`** so each name denotes an exact set. A buffer is valid as `(null, 0)`, `(non-null, 0)` or `(non-null, non-0)`; only `(null, non-0)` is malformed. Checking size first makes `empty_payload` mean "nothing to send" — both spellings — and leaves `null_buffer` for broken input: the malformed case here, an empty `Message` in the `(Message&&)` form.
- **`payload_too_big` goes last, after the null check** — a claim about the bytes the pointer refers to, so the pointer must be checked first.
- **`send_message(Message&&)` checks null, then empty.** The size limit was enforced when the `Message` was constructed, so there is no too-big check. The `Message` releases its packet first, and the checks run on the packet: an empty `Message` (default-constructed, moved-from or already sent) has no buffer, so `null_buffer` comes first, before anything reads the header; a complete `Message` with a zero-length payload gets `empty_payload`, as in the `(data, size)` form.

## Send logout request (client)

- Two layers. `Connection::send_logout_request` checks `connection_` then delegates to `Tcp_connection::send_logout_request_packet`, which gates on `logged_in`. `Client::send_logout_request` iterates all connections.
- **Sending logout closes the connection**, mirroring the server's graceful-reject drain: `prepare_graceful_disconnect` stamps `Disconnect_reason::logout_request` before the packet is queued, and `write_success` calls `disconnect()` on that packet's completion. The client does not wait to be dropped. Stamping first means `logout_request` survives even if the server closes mid-drain, and `is_retryable(logout_request)` is `false`, so no reconnect follows.
- The packet sends via `async_write_guaranteed` — the close depends on its completion, so it must not be droppable at `write_buffer_full`.
- `Client::send_logout_request` returns `void` (user is closing anyway; per-connection error handling available via `Connection` layer if needed).
- No `asio::post` — same contract as `send_message` (user's responsibility to be on the io thread).

## Process logout request (server)

- `Tcp_connection::process_logout_request` validates payload size and `logged_in` state, fires `handler_->logout_request()`, then `disconnect(Disconnect_reason::logout_request)`.
- No `has_session_ended()` guard on the logout notification — logout is real intent during the post-session-end tail. Differs from `process_unsequenced_data` which suppresses delivery after session end.
- User sees two notifications per logout: `logout_request()` at packet receipt, then the disconnect callback with `Disconnect_reason::logout_request` from the closed cascade.

## End of session (client)

- Receiving `End_of_session_packet` fires `Client::on_end_of_session()` once; `Client::has_session_ended()` exposes the same fact for later query. The callback is the edge, the access function the level.
- **The library does not act on it.** Sends are not refused, and sequenced data arriving after the marker is delivered normally. What a server does after End of Session is the server's business; the client reports and leaves the decision to the user.
- Session end is tracked only on `Client`, never per-connection. A client cannot be sure it received the marker — one that dropped beforehand never will, since it is sent once and not re-sent on later logins — and with redundant connections some may hold it while others don't. Gating on it would let identical calls behave differently depending on which connection happened to see the announcement.

## End of session (server)

- `Server::end_session()` sends `End_of_session_packet` to the attached connection of each port and sets `Port::has_session_ended_`. It does not close — `Server::stop()` is the hard stop, and the gap between them is a tail in which an already-connected client receives nothing.
- **The replay window precedes `end_session()`.** `Port::send_packet()` returns `Write_error::session_ended` once `has_session_ended_` is set, which is never cleared, so nothing can be sent afterwards. The gap between the last new message and the `end_session()` call is the only chance for a client that dropped to reconnect and collect the messages it missed; call `end_session()` immediately after the last new message and they are lost to it.
- **Logins are rejected after End of Session** — `Login_reject_reason::session_ended`, carried as `session_not_available` on the wire, which the protocol's own gloss covers: "either invalid or not available". Checked after the password, so an unauthenticated client cannot probe session state, and before the session match, since once the session has ended no requested session would be accepted either.
- Together with sends being blocked, that makes both halves of the protocol's sentence hold: "The connection will be closed shortly after this packet, **and** the user will no longer be able to reconnect to the current session." There is no replay window after End of Session; a server must leave one before it.

## Connection takeover (server)

When a login **succeeds** for a username with an existing `connection_` set on the matching `Port`, the prior connection is **superseded**: `Port::on_login_request` calls `connection_->supersede()` — after the password/session checks pass — before reassigning `connection_`. A rejected login leaves the existing connection untouched (an invalid login can't knock off the live one). `supersede()` is a sibling of `close()` — both delegate to `disconnect()`, differing only in the `Disconnect_reason` carried.

`Port::on_closed(Tcp_connection&)` is identity-aware: the bumped connection's later drain calls `port_->on_closed(*this)` with the *old* connection, which doesn't match the (now-new) `connection_` and is a no-op. Without the check, the old drain would clobber the new pointer.

User-visible callbacks (server side, same `Port_handler` for both sessions):
- `login_success(...)` for the new session fires synchronously from `on_login_request`.
- `disconnect(Disconnect_reason::superseded)` for the prior session fires later from the closed cascade.

The bumped connection's *client* sees `disconnect(Disconnect_reason::peer_closed)` — the protocol has no "you were superseded" packet, so the client only knows its peer dropped.

## Sequence number tracking (client)

- `Client::next_sequence_number_` (default 1, settable via `set_next_sequence_number`) is the canonical counter. Each `Connection` holds its own `next_sequence_number_` for per-physical accounting.
- On `on_connect_success`, Connection pulls Client's current value and sends it in `Login_request_packet`. On `on_login_success`, validates `response.next_sequence_number`: non-0 request requires exact match (`sequence_number_too_low`/`too_high`); 0 request bootstraps Client's counter on the first response and requires `<= Client::next` on subsequent (else `sequence_number_ahead_of_session`); `response == 0` is `protocol_violation`.
- `Connection::on_sequenced_data` labels each incoming packet with its current counter then bumps, delivers `(seq, data, size)` to `Client`. `Client::on_sequenced_data` drops `seq < next`, otherwise advances `next = seq + 1` and forwards.
- **Invariant:** `Connection::next_ <= Client::next` always — enforced by login validation, preserved by lockstep advancement. Makes `seq > Client::next` provably unreachable; the assert in `Client::on_sequenced_data` documents this.

## Sequence number tracking (server)

- `Port::next_sequence_number_` (default 1, settable via `set_next_sequence_number`) is the per-port counter.
- `Port::send_message` bumps the counter on `send_packet` success (`Write_error::none` only — `write_buffer_full` does not bump). The counter is the message's implicit sequence number; it isn't carried in the packet payload.
- `Port::on_login_request`: if `request.next_sequence_number != 0 && < current`, rewinds the counter to the requested value (replay scenario). Otherwise leaves it alone. Response always carries the (possibly rewound) counter value.
- **No library-side message store.** The user holds payloads keyed by sequence number and feeds them via `send_message`. For replay, the user observes `login_accepted.next_sequence_number` and feeds messages until caught up to their canonical, then resumes live.
- Counter commits eagerly at send (not at write-completion). Messages assigned a sequence number via `send_message` keep that number even if the connection dies before flush; recovery is via replay on the next connection.

## Session validation (client)

- `Connection::on_login_success` validates `response.session` against `session_`: if `session_` is non-empty and they differ, disconnect with `Disconnect_reason::session_mismatch`. Empty `session_` accepts any value and locks it in for future reconnects.
- One predicate covers three cases: first login with a specific session requested (must match), first login with empty session (accept anything, lock in), reconnect after a successful login (must match the previously-locked-in value).
- Checked before sequence number validation — session identity is more fundamental than sequence positioning, so fail-fast at the session level before doing sequence math.
- No rollover handling. If the server changes the session, the client disconnects with `session_mismatch` rather than attempting a transition. Revisit if rollover ever becomes a real use case.

## Heartbeat tracking

Periodic activity monitoring while logged in. Each `Tcp_connection` owns a `Heartbeat_timer`, starts it at the transition to `logged_in`, stops on disconnect.

**Timeouts are named by what we wait for, not who uses it.** `client_heartbeat_timeout` = "timeout waiting for client heartbeats" — server uses it. `server_heartbeat_timeout` — client uses it.

**Send counting** (`increment_send_count`): only the per-side data packet — `Unsequenced_data_packet` (client) / `Sequenced_data_packet` (server). Heartbeats, login, logout, debug excluded. Counting the heartbeat we just sent would defeat the elision-when-other-traffic rule and produce every-other-period heartbeats. Counted at queue success (`send_packet` on `Write_error::none`), not at write completion (`write_success`) — keeps the count aligned with send intent so a packet still queued suppresses its window's heartbeat instead of triggering a redundant one behind it.

**Receive counting** (`increment_receive_count`): data, heartbeat, end-of-session. Debug excluded under the narrow "real protocol activity" reading. Pre-login packets are rejected as `unexpected_sequence` rather than counted — heartbeat tracking only runs while logged in.

**`heartbeat_send_due`** — Tcp_connection sends the side's heartbeat packet with `(void)socket_.async_write(...)`, discard failure as best effort (buffer-full implies other traffic flowing, closing implies we're shutting down anyway).

**`heartbeat_receive_timeout`** — Tcp_connection disconnects with `Disconnect_reason::heartbeat_timeout`.

## Login timer

One-shot per side, watching for the next login-flow packet.

- **Server**: starts in `Tcp_connection`'s constructor (post-accept, pre-login), waits `login_request_timeout` for `Login_request_packet`. Stops at the top of `process_login_request` after size/state validation succeeds.
- **Client**: starts in `connect_success` after queuing `Login_request_packet`, waits `login_response_timeout` for `Login_accepted_packet` / `Login_rejected_packet`. Stops at the top of `process_login_accepted` / `process_login_rejected` after size/state (and field) validation succeeds.

**Explicit stop after validation**, not at the start of the function — expresses "we received a well-formed login packet." Failure paths (size/state mismatch, malformed field) rely on the disconnect cascade to stop the timer.

**Two separate timers, not a shared `asio::steady_timer`.** Login and heartbeat lifecycles are sequential (login before logged_in, heartbeat after), so sharing would work, but coordinating cancel + re-arm between two helpers introduces fragile ordering between otherwise-independent objects. `asio::steady_timer` is cheap; keep them independent.

**`login_timer_expired`** — Tcp_connection disconnects with `Disconnect_reason::login_timeout`.

## Debug banners

A static, library-owned debug greeting, set per config-level object and sent automatically as the connection opens. Three levels: `Acceptor` (per-endpoint, server), `Port` (per-user, server), `Connection` (per-host, client).

- **Ahead of the login packet — by design.** The protocol defines the login request/response (`login_request`/`login_accepted`/`login_rejected`) as the "first *non-debug* packet"; debug may precede it.
- **Best-effort** — `(void)`-discarded; losing a diagnostic greeting is harmless. The must-deliver login packet is protected separately (see [Login-flow delivery guarantee](#login-flow-delivery-guarantee)).
- **Connection-level on the client** (not Client-level): the redundant physical connections go to different hosts, so the banner is per-host config, like the connection's credentials.
- **Server pre-login access asymmetry:** the server user has no `Port` until login, so the `connected`-state banners (acceptor and port) are the *only* pre-login debug there — the user can't reach the connection to send any. The client user *does* hold the `Connection` pre-login, so they can send debug themselves.

## Login-flow delivery guarantee

The login packets — client `login_request`, server `login_accepted`/`login_rejected` — must reach the wire even when the send queue is full, which a plain `async_write` can't promise: a write queued ahead (a debug banner, or a client `send_debug`) fills the queue, and the login packet then hits `write_buffer_full` and is dropped — the preceding write goes out fine; the login packet is the casualty. Two mechanisms prevent that:

- **Guaranteed send.** The must-deliver login packet sends use `Socket::async_write_guaranteed`, which bypasses `write_packets_limit_` and always queues — so a full queue can never drop a login packet at `write_buffer_full`. The queue can then exceed its limit by one — only one login packet per handshake.
- **Graceful-reject drain.** A rejected login calls `prepare_graceful_disconnect` (state → `disconnecting`) then queues `login_rejected`; the close must wait for the reject to flush. `write_success` closes only on the reject's completion. If the reject write itself fails, `write_failure` → `disconnect()` still fires — no hang.

## Drain coordination

`Tcp_connection` holds multiple async-owning subsystems (socket, login timer, heartbeat timer). Destroying it synchronously when `Socket::closed()` fires would dereference captured `this` from the other pending operations.

Each subsystem has a paired flag on `Tcp_connection` and posts a drain-complete signal. `maybe_signal_closed` fires the upper-layer `on_closed` only when all are drained:

```cpp
if (!socket_closed_ || !login_timer_stopped_ || !heartbeat_timer_stopped_)
  return;
```

**Defaults reflect the lifecycle:**
- `socket_closed_ = false` — Socket is always active over the connection's life; produces exactly one `closed()` signal.
- `login_timer_stopped_ = true`, `heartbeat_timer_stopped_ = true` — Timers don't always activate. Defaulting "drained" means pre-login disconnects don't wait for signals that won't come. Flipped to false at `start()`, back to true on the `*_stopped` callback.

`disconnect()` calls `subsystem.stop()` on each timer unconditionally — `stop()` is idempotent (early-returns on `!started_`). Order is declaration order: `socket_.close()`, `login_timer_.stop()`, `heartbeat_timer_.stop()`.

## Connection lifecycle and destruction

The closed cascade enables value-owned `Tcp_connection` without `shared_ptr`:

1. `socket_.close()` sets `closing_=true`, cancels pending ops, calls `Socket::maybe_signal_closed`.
2. `Socket::maybe_signal_closed` posts `Socket::Handler::closed()` once all `*_pending_` flags drain (via `asio::post`, never inline).
3. Each owned timer (`login_timer_`, `heartbeat_timer_`) follows the same pattern after `stop()` — drains its pending `async_wait`, posts a `*_stopped` signal.
4. `Tcp_connection::closed()` and each `*_timer_stopped` callback set their respective drain flag, then call `Tcp_connection::maybe_signal_closed`. The upper-layer fire happens only when all flags indicate drained (see [Drain coordination](#drain-coordination)).
5. From `Tcp_connection::maybe_signal_closed`:
   - Client: `Connection::on_closed(reason)` resets the `std::optional<Tcp_connection>` — destroying the `Tcp_connection` — and fires disconnect from `Connection` on `Connection_handler`.
   - Server: `Acceptor::on_closed(connection, port_handler, reason)` removes `connection` from the `std::list<Tcp_connection>` — destroying the `Tcp_connection` — and fires disconnect from `Acceptor` on the appropriate handler — `Port_handler` if logged in, `Acceptor_handler` otherwise.
6. Synchronous destruction inside `Tcp_connection::maybe_signal_closed` is safe because all sources have posted their drain signals before this point.

Disconnect callback timing: fires **from the closed cascade** (post-drain across all sources), not from `Tcp_connection::disconnect`. The state machine's transition to `disconnected` is decoupled from the user notification.

## Public connect/close (client `Connection`)

`Connection::connect()` and `Connection::close()` are public. Users can individually manage a redundant physical connection (e.g. close a misbehaving one without affecting others).
- `connect()` guarded with `!client_->started()`, `connection_` (already connected), and `reconnect_timer_.started()` (retry already pending) — bails as no-op on any.
- `close()` has no started guard — `connection_` null check is the meaningful gate, and a started guard would interfere with `Client::stop` iterating. Also stops the reconnect timer and resets `reconnect_next_delay_` to zero, so a subsequent `connect()` starts the backoff curve fresh.

## Reconnect (client)

Per-`Connection` automatic reconnect with library-owned backoff. After a retryable disconnect, `Connection::on_closed` schedules a retry through `Reconnect_timer`; the timer fires, `Connection` constructs a fresh `Tcp_connection`, and the next login attempt proceeds. The design is library-owned (not user-driven) because the retryability classification is a library property, not a user preference — same answer for every user. Each redundant physical connection retries independently; there's no Client-level coordination of retries.

**Retryable vs terminal classification.** `is_retryable(Disconnect_reason)` in `connection.cpp`'s anonymous namespace is the single source of truth. Retryable: `peer_closed`, `connect_failure`, `transport_error`, `login_timeout`, `heartbeat_timeout`. All other reasons are terminal — `on_closed` short-circuits before scheduling.

**No retry on reconnect-timer-internal error.** `Connection::reconnect_timer_error` fires `transport_error` to the user and stops — no further `schedule_reconnect`. The retry version was implemented and reverted: if asio's timer infrastructure is broken, the next attempt's `Login_timer`/`Heartbeat_timer` fail too, *and* a persistently throwing `expires_after` tight-loops the io thread — even with `asio::post` between attempts to break sync recursion, each `schedule_reconnect → start → throw → error → schedule_reconnect` round happens back-to-back with the backoff value growing in the callback but no actual wait imposed since the timer can't arm. Absence of `reconnect_scheduled` after this `transport_error` is the "give up" signal; user can call `connect()` directly to re-engage.

**Backoff curve.** Constants in `constants.h`: `reconnect_initial_delay = 1s`, `reconnect_max_delay = 30s`, `reconnect_delay_multiplier = 2`. Progression: 0, 1, 2, 4, 8, 16, 30, 30, … The 0s first step is deliberate — a transient blip deserves an immediate retry. `Connection::reconnect_next_delay_` holds the *next* delay to use (same semantics as `next_sequence_number_`): captured at use, then bumped. Reset to 0s on `on_login_success` (healthy session restarts the curve) and on `close()` (user-initiated reset).

**User contract via `reconnect_scheduled(delay)`.** Fires from inside `on_closed` immediately after `disconnect(reason)`, same call stack, no `asio::post` between them — observers see the two back-to-back or just `disconnect` alone, decisively. Absence of `reconnect_scheduled` following `disconnect` is the terminal signal. The callback fires even for `delay = 0` — the timer still imposes one io tick of delay, and reporting it gives the user a uniform "retry pending" signal across the curve.

**0s goes through the timer, not bypassed.** It's tempting to special-case `delay == 0` as a direct emplace or `asio::post`, but the timer is what gives `close()` a handle to cancel an armed retry and `connect()` a gate against re-entry while a retry is pending.

## Failure handling

Three handler callbacks report transport-layer failures: `connect_failure`, `transport_error`, `protocol_violation`. Each is wired through a `Tcp_connection::handle_*` helper with the same two-line shape — fire the handler callback, then `disconnect(Disconnect_reason::<X>)`. The `disconnect()` call encapsulates state change, socket close, and idempotent timer stops, so the handlers don't open-code any of that.

**Two-notification contract.** User receives the specific failure callback at the failure point, then the disconnect callback from the closed cascade with the matching `Disconnect_reason`.

**Server pre-login routing.** A pre-login-capable callback checks `handler_` (the `Port_handler`): if set (logged in), the per-port handler fires; otherwise the per-acceptor handler (`acceptor_handler_`) fires — or drops, when there's no acceptor-level equivalent. So `debug` / `transport_error` / `protocol_violation` → `Acceptor_handler`; `write_buffer_empty` (port-only) → drop. `login_failure` (acceptor-only) fires on the `Acceptor_handler` unconditionally — a reject is a pre-login-only event. Client-side always has `handler_` (the `Connection_handler`) set, so no branching.

**Operation strings.** Format is `"<category> <function_name>"`:
- `<function_name>` is the literal C++ identifier of the failed call (`"async_read"`, `"async_write"`, `"expires_at"`, `"async_wait"`).
- `<category>` (`"socket"`, `"timer"`) is included only when the callback spans categories. `transport_error` covers socket and timer failures and carries the prefix. `listen_setup_failure` and `connect_failure` are single-category and omit it.

## Login reject reasons

Each side has its own `Login_reject_reason`, with no enumerator in common.

- **Server** (`server/types.h`) names the *cause*: `user_not_found`, `incorrect_password`, `session_ended`, `invalid_session`.
- **Client** (`client/types.h`) names what arrived on the *wire*: `not_authorized`, `session_not_available`, and `invalid_reject_reason` for a code the protocol doesn't define.
- `Login_reject`'s constructor maps cause to wire code, so the server's richer reason reaches its own `login_failure` while the client sees only the two the protocol carries.

## Coding conventions

- Async calls (socket_.async_*) go after all state changes and callbacks.
- `socket_.close()` goes after callbacks (disconnect, connect failure).
- Handler call after state change — but only on *success / state-advancing* paths, where the handler may immediately act on the newly-valid connection. *Failure / teardown* paths deliberately invert it: the notification fires the moment the outcome is known, against a still-coherent connection (socket open, timers live, state unchanged), and `disconnect(reason)` runs last as the final lifetime step. A user acting on the connection from inside the notification therefore sees the live connection that just failed, not one that's already been torn down.
- **`login_success` placement is side-specific.** *Client* (`process_login_accepted`) fires it **unconditionally** — a post-accept `session_mismatch`/sequence rejection still notifies first, then `disconnect(reason)` (the failure-invert). So client `login_success` means "the server accepted the login," not "a stable session". *Server* (`process_login_request`, accept branch) fires it **after** the `login_accepted` async_write — a deliberate exception to "async socket calls after all callbacks," so a user send from the callback can't precede `login_accepted` (the first non-debug packet).
- Upper-layer calls before handler callbacks.
- Handler notifications fire at the lowest layer that reaches the handler. Reaching a handler is not a reason to go up (hold the handler pointer); reading a value for a filter is not either (use an access function). When an upper layer owns the *decision*, it passes the result *down* for `Tcp_connection` to fire rather than firing there itself — a `Disconnect_reason` on the client, a `Login_reject(reason)` on the server. The sole call made from an upper layer is destroy-time `disconnect`, fired from the owner (`Connection` / `Acceptor`), not `Tcp_connection`, because closing destroys the `Tcp_connection`.
- `[[nodiscard]]` reserved for error types or `expected` (error-bearing returns). State machine bool returns are not marked nodiscard — they're informational/optimizational, ignoring is not a bug.
- `Connection_state` return stored as `state_changed`; not inlined into if-condition since the function has side effects.
- No default parameter on `Connection_state::disconnect` — callers always pass an explicit reason. The no-arg `Tcp_connection::disconnect()` exists for `read_aborted` (socket closed from our side, `reason_` always set).
- `initiate_disconnect` is server-only now, narrowed to the graceful login-rejected path and renamed `prepare_graceful_disconnect` at `Tcp_connection`. Non-graceful paths transition straight to disconnected via `disconnect()`.
- `read_success` has two `!state_.is_closing()` guards. The first precedes `process_packet`, so a packet already in flight when the close decision lands is discarded unprocessed. The second precedes the re-arm of `socket_.async_read()`, so no reads are queued after the close decision.
- Timer setup (`<timer>_stopped_ = false` flag flip + `<timer>.start()`) goes after state changes and callbacks but before any `socket_.async_*` calls. Convention plus defensive against hypothetical synchronous async completion.
- Timeout constants are named by *what we wait for*, not who uses it: `client_heartbeat_timeout` = "timeout waiting for client heartbeats" → server uses it; `server_heartbeat_timeout` → client uses it. Same shape for `login_request_timeout` (server-side wait) / `login_response_timeout` (client-side wait).
- Packet field validation (`Packet_error::invalid_field_value`) belongs in `Tcp_connection`'s `process_*` functions, after `read(...)` and before any side effect — e.g. `response.next_sequence_number == 0` in `process_login_accepted`. Watch `process_sequenced_data`'s `has_session_ended_` check: the flag lives on `Connection`, but it yields a `Packet_error` like any other guard, so it belongs ahead of the side effects — here the heartbeat count bump.
- `Login_timer`/`Heartbeat_timer` callers must wait for the `*_stopped` signal before destroying the helper — pending `async_wait` from the owned timer would otherwise dereference dangling memory. `Reconnect_timer` is exempt because its holder (`Connection`) isn't destroyed mid-life; pending waits drain via io thread join.
- Timer error callbacks are suppressed once `stop()` has been called. Applies uniformly to `Login_timer`, `Heartbeat_timer`, and `Reconnect_timer`: `stop()`'s cancel catch swallows the error silently, and `on_expiry`'s `!started_` gate at the top drops aborted, success-that-raced-cancel, and error-that-raced-cancel uniformly. Reasoning: once the holder has signalled "done with this timer," nothing the timer produces is actionable — routing the error through the handler would cause a redundant `disconnect(transport_error)` cascade, or worse, an unwarranted one that tears down the connection during a happy-path stop (e.g., login → heartbeat). A side effect of dropping the explicit `!= operation_aborted` check: aborted *without* a prior `stop()` (which shouldn't happen in normal flow) is now surfaced as an error, making unexpected cancellation visible.
