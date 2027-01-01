#include "SecureClient.h"

#include <Network.h>

// wolfSSL is only pulled in when explicitly enabled. This keeps the default SDK
// build free of the wolfSSL dependency while leaving a single, well-defined
// integration point for the TLS 1.3 transport.
#if defined(FREEINK_NET_WOLFSSL)
#include <wolfssl/ssl.h>
#include <wolfssl/error-ssl.h>
#include <wolfssl/wolfcrypt/error-crypt.h>
#include <wolfssl/wolfcrypt/wolfmath.h>
#if defined(FREEINK_WOLFSSL_RETAIN_INPUT_BUFFER)
#include <wolfssl/internal.h>
#include <atomic>
#endif
#endif

namespace freeink {

bool SecureClient::tls13Available() {
#if defined(FREEINK_NET_WOLFSSL)
  return true;
#else
  return false;
#endif
}

SecureClient::~SecureClient() { stop(); }

void SecureClient::setCACert(const char* rootCA) {
  _rootCA = rootCA;
  _insecure = false;
}
void SecureClient::setInsecure() { _insecure = true; }

#if defined(FREEINK_NET_WOLFSSL)

namespace {
#if defined(FREEINK_WOLFSSL_RETAIN_INPUT_BUFFER)
// Admission only, never an allocator hook or a buffer loan. One connection
// reserves proactively; others retain their existing on-demand allocation path.
std::atomic<SecureClient*> recordReservationOwner{nullptr};
constexpr int kFullRecordCapacity = (1 << 14) + 256 + 64;
#endif

// Bridge wolfSSL's I/O to the underlying TCP transport.
#if defined(FREEINK_NET_EXTERNAL_TRANSPORT)
using TcpTransport = Client;
#else
using TcpTransport = WiFiClient;
#endif
int wcSend(WOLFSSL* /*ssl*/, char* buf, int sz, void* ctx) {
  auto* t = static_cast<TcpTransport*>(ctx);
  const int n = t->write(reinterpret_cast<const uint8_t*>(buf), sz);
  if (n <= 0) {
    // A dead transport must surface as CONN_CLOSE: mapping it to WANT_WRITE
    // makes the handshake spin until the deadline instead of failing fast.
    if (!t->connected()) return WOLFSSL_CBIO_ERR_CONN_CLOSE;
    return WOLFSSL_CBIO_ERR_WANT_WRITE;
  }
  return n;
}
int wcRecv(WOLFSSL* /*ssl*/, char* buf, int sz, void* ctx) {
  auto* t = static_cast<TcpTransport*>(ctx);
  if (!t->connected() && t->available() == 0) return WOLFSSL_CBIO_ERR_CONN_CLOSE;
  if (t->available() == 0) return WOLFSSL_CBIO_ERR_WANT_READ;
  const int n = t->read(reinterpret_cast<uint8_t*>(buf), sz);
  if (n <= 0) return WOLFSSL_CBIO_ERR_WANT_READ;
  return n;
}

bool isWantIo(const int err) {
  // Only the wolfSSL_get_error() codes. The WOLFSSL_CBIO_ERR_* callback return
  // codes never come out of wolfSSL_get_error and collide with fatal wolfCrypt
  // errors (MP_MEM is -2 == WOLFSSL_CBIO_ERR_WANT_READ); matching them here made
  // an out-of-memory handshake spin until the deadline instead of failing fast.
  return err == WOLFSSL_ERROR_WANT_READ || err == WOLFSSL_ERROR_WANT_WRITE;
}

bool isOutOfMemory(const int err) {
  // wolfSSL reports a failed allocation inside RSA math as MP_EXPTMOD_E.
  if (err == MEMORY_E || err == MP_MEM || err == MP_EXPTMOD_E) return true;
  // PEER_KEY_ERROR also means a bad server key. Decoding an RSA key allocates
  // blocks of about 9KB, so blame memory only when such a block may not fit.
  constexpr uint32_t kKeyDecodeBlock = 16 * 1024;
  return err == PEER_KEY_ERROR && ESP.getMaxAllocHeap() < kKeyDecodeBlock;
}
}  // namespace

int SecureClient::connectWithMethod(const char* host, uint16_t port, void* method, const char* label) {
#if defined(FREEINK_WOLFSSL_DEBUG)
  // Routes wolfSSL's internal trace through wolfSSL_Arduino_Serial_Print (the
  // application provides that hook). Shows exactly where a handshake stalls.
  static bool debugEnabled = false;
  if (!debugEnabled) {
    wolfSSL_Debugging_ON();
    debugEnabled = true;
  }
#endif
  const uint32_t started = millis();
  stop();
  const uint32_t timeoutMs = getTimeout();
  if (abortRequested()) return 0;
#if defined(FREEINK_NET_EXTERNAL_TRANSPORT)
  if (!_externalTransport)
#endif
    _transport.setConnectionTimeout(timeoutMs);
  _tcpConnected = false;
  if (!transport().connect(host, port)) {
    if (Serial) Serial.printf("[SecureClient] TCP connect failed (%s): %s:%u\n", label, host, port);
    return 0;
  }
  _tcpConnected = true;
  if (abortRequested()) {
    transport().stop();
    return 0;
  }

  auto* ctx = wolfSSL_CTX_new(static_cast<WOLFSSL_METHOD*>(method));
  if (!ctx) {
    _outOfMemory = true;
    if (Serial) Serial.printf("[SecureClient] CTX alloc failed (%s), free heap %u\n", label, (unsigned)ESP.getFreeHeap());
    transport().stop();
    return 0;
  }
  _ctx = ctx;

  if (_insecure) {
    wolfSSL_CTX_set_verify(ctx, WOLFSSL_VERIFY_NONE, nullptr);
  } else if (_rootCA) {
#if defined(FREEINK_NET_EXTERNAL_TRANSPORT)
    const int loaded = wolfSSL_CTX_load_verify_buffer(ctx, reinterpret_cast<const unsigned char*>(_rootCA),
                                                      strlen(_rootCA), WOLFSSL_FILETYPE_PEM);
    if (_externalTransport && loaded != WOLFSSL_SUCCESS) {
      stop();
      return 0;
    }
    if (_externalTransport) wolfSSL_CTX_set_verify(ctx, WOLFSSL_VERIFY_PEER, nullptr);
#else
    wolfSSL_CTX_load_verify_buffer(ctx, reinterpret_cast<const unsigned char*>(_rootCA),
                                   strlen(_rootCA), WOLFSSL_FILETYPE_PEM);
#endif
  }
  wolfSSL_SetIORecv(ctx, wcRecv);
  wolfSSL_SetIOSend(ctx, wcSend);

  auto* ssl = wolfSSL_new(ctx);
  if (!ssl) {
    _outOfMemory = true;
    if (Serial) Serial.printf("[SecureClient] SSL alloc failed (%s), free heap %u\n", label, (unsigned)ESP.getFreeHeap());
    stop();
    return 0;
  }
  _ssl = ssl;
  wolfSSL_SetIOReadCtx(ssl, &transport());
  wolfSSL_SetIOWriteCtx(ssl, &transport());
  // Chain verification alone accepts any certificate under the pinned root.
#if defined(FREEINK_NET_EXTERNAL_TRANSPORT)
  const int sni = wolfSSL_UseSNI(ssl, WOLFSSL_SNI_HOST_NAME, host, strlen(host));
  const int domain = _insecure ? WOLFSSL_SUCCESS : wolfSSL_check_domain_name(ssl, host);
  if (_externalTransport && (sni != WOLFSSL_SUCCESS || domain != WOLFSSL_SUCCESS)) {
    stop();
    return 0;
  }
#else
  wolfSSL_UseSNI(ssl, WOLFSSL_SNI_HOST_NAME, host, strlen(host));
  if (!_insecure) wolfSSL_check_domain_name(ssl, host);
#endif
#if defined(WOLFSSL_TLS13) && defined(HAVE_CURVE25519)
  // MEMFIX-PORT: pin the TLS 1.3 key_share to X25519. wolfSSL's default is a
  // P-256 share, generated with fast-math bignums that WOLFSSL_SMALL_STACK
  // heap-allocates at ~4KB apiece (FP_MAX_BITS-sized) -- at the free-heap
  // levels a reading session leaves (~45-50KB) that keygen fails with MP_MEM
  // and the ClientHello is never sent. Curve25519 uses fixed 32-byte field
  // arithmetic with no bignum temporaries. A server without X25519 answers
  // with a HelloRetryRequest and wolfSSL falls back to its group list.
  wolfSSL_UseKeyShare(ssl, WOLFSSL_ECC_X25519);
#endif
#ifdef HAVE_MAX_FRAGMENT
  // Ask the peer to cap TLS records at 2KB (RFC 6066 max_fragment_length).
  // wolfSSL sizes its receive buffer to each incoming record, so a default
  // 16KB record demands a ~17KB contiguous allocation per record -- measured
  // failing (MEMORY_E mid-download) at the ~20KB free heap a busy activity
  // leaves. With 2KB records the receive buffer stays trivial. Servers that
  // ignore the extension keep 16KB records and behave as before.
  wolfSSL_UseMaxFragment(ssl, WOLFSSL_MFL_2_11);
#endif

  // The recv callback is non-blocking (returns WANT_READ when no bytes are
  // buffered), so wolfSSL_connect must be retried across handshake round-trips
  // rather than called once.
  const uint32_t deadline = millis() + timeoutMs;
  int ret;
  while ((ret = wolfSSL_connect(ssl)) != WOLFSSL_SUCCESS) {
    const int err = wolfSSL_get_error(ssl, ret);
    if (!isWantIo(err)) {
      if (isOutOfMemory(err)) _outOfMemory = true;
      if (Serial) Serial.printf("[SecureClient] wolfSSL_connect failed (%s): %d\n", label, err);
      stop();
      return 0;
    }
    if (abortRequested()) {
      if (Serial) Serial.printf("[SecureClient] handshake aborted by caller (%s)\n", label);
      stop();
      return 0;
    }
    if (static_cast<int32_t>(millis() - deadline) >= 0) {
      if (Serial) {
        Serial.printf("[SecureClient] handshake timeout (%s): last err %d, transport %s, free heap %u\n", label, err,
                      transport().connected() ? "up" : "down", (unsigned)ESP.getFreeHeap());
      }
      stop();
      return 0;
    }
    delay(5);
  }
  _connected = true;
  _outOfMemory = false;  // the first attempt may have run out before this one succeeded
  if (Serial) {
    Serial.printf("[SecureClient] handshake ok (%s): %s / %s in %lu ms\n", label, wolfSSL_get_version(ssl),
                  wolfSSL_get_cipher(ssl), (unsigned long)(millis() - started));
  }
  return 1;
}

void SecureClient::reserveFullRecord() {
#if defined(FREEINK_WOLFSSL_RETAIN_INPUT_BUFFER)
  auto* ssl = static_cast<WOLFSSL*>(_ssl);
  if (!_connected || !ssl) return;
#ifdef HAVE_MAX_FRAGMENT
  if (ssl->max_fragment < MAX_RECORD_SIZE) return;
#endif
  const auto& input = ssl->buffers.inputBuffer;
  // Do not relocate unread ciphertext or a buffer still referenced by plaintext.
  // Normal wolfSSL reads will consume it and grow on demand if necessary.
  if (input.bufferSize >= kFullRecordCapacity || input.length != input.idx ||
      ssl->buffers.clearOutputBuffer.length != 0) return;
  SecureClient* expected = nullptr;
  if (!recordReservationOwner.compare_exchange_strong(expected, this)) return;
  // ~16.7 KB is too large for a task stack or permanent DRAM. GrowInputBuffer
  // allocates through wolfSSL's own allocator and transfers ownership to ssl;
  // the consumer's retention patch reuses it until wolfSSL_free().
  if (GrowInputBuffer(ssl, kFullRecordCapacity, 0) != 0) {
    recordReservationOwner.store(nullptr);
    if (Serial) Serial.printf("[SecureClient] no full-record buffer, max block %u\n",
                              (unsigned)ESP.getMaxAllocHeap());
  }
#endif
}

bool SecureClient::abortRequested() {
  if (!_shouldAbort || !_shouldAbort()) return false;
  _aborted = true;
  return true;
}

int SecureClient::connect(const char* host, uint16_t port) {
  _aborted = false;
  _outOfMemory = false;
  stop();
#if defined(FREEINK_NET_EXTERNAL_TRANSPORT)
  if (_externalTransport && (_insecure || !_rootCA)) return 0;
  if (abortRequested() || (!_externalTransport && !hostResolves(host))) return 0;
#else
  if (abortRequested() || !hostResolves(host)) return 0;
#endif
  // Negotiate the highest mutually supported version rather than pinning TLS 1.3:
  // self-hosted / Let's Encrypt nginx often tops out at TLS 1.2, and a 1.3-only
  // client fails those handshakes outright. v23 still selects 1.3 when the peer
  // offers it (WOLFSSL_TLS13 is enabled) and falls back to 1.2 otherwise.
  if (connectWithMethod(host, port, wolfSSLv23_client_method(), "auto")) return 1;
  // Only a failed handshake can be a TLS version problem; don't retry a dead host.
  if (_aborted || !_tcpConnected) return 0;

  // Some TLS 1.2-only servers are intolerant of a TLS 1.3-capable ClientHello
  // and abort with a fatal handshake_failure alert. Retry with an explicit
  // TLS 1.2 ClientHello before giving up.
  if (Serial) Serial.println("[SecureClient] retrying with TLS 1.2-only handshake");
  return connectWithMethod(host, port, wolfTLSv1_2_client_method(), "tls1.2");
}

int SecureClient::connect(IPAddress ip, uint16_t port) {
  char host[16];
  snprintf(host, sizeof(host), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
  return connect(host, port);
}

size_t SecureClient::write(const uint8_t* buf, size_t size) {
  if (!_connected) return 0;
  const int n = wolfSSL_write(static_cast<WOLFSSL*>(_ssl), buf, size);
  return n > 0 ? static_cast<size_t>(n) : 0;
}

int SecureClient::read(uint8_t* buf, size_t size) {
  if (!_connected) return -1;
  auto* ssl = static_cast<WOLFSSL*>(_ssl);
  const int n = wolfSSL_read(ssl, buf, size);
  if (n > 0) return n;

  const int err = wolfSSL_get_error(ssl, n);
  if (isWantIo(err)) return 0;
  if (err == WOLFSSL_ERROR_ZERO_RETURN) {
    _connected = false;
    return 0;
  }
  if (isOutOfMemory(err)) _outOfMemory = true;
  // A mid-stream failure is invisible to callers (they just see the connection
  // die); the error code distinguishes an OOM (MEMORY_E -125) from a peer
  // drop or MAC failure.
  if (Serial) {
    Serial.printf("[SecureClient] read failed: %d, free heap %u, max block %u\n", err, (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getMaxAllocHeap());
  }
  _connected = false;
  return -1;
}

int SecureClient::available() {
  if (!_connected) return 0;
  return wolfSSL_pending(static_cast<WOLFSSL*>(_ssl)) + transport().available();
}

void SecureClient::stop() {
  if (_ssl) { wolfSSL_free(static_cast<WOLFSSL*>(_ssl)); _ssl = nullptr; }
#if defined(FREEINK_WOLFSSL_RETAIN_INPUT_BUFFER)
  // Release admission only after wolfSSL has freed its connection-owned memory.
  SecureClient* expected = this;
  recordReservationOwner.compare_exchange_strong(expected, nullptr);
#endif
  if (_ctx) { wolfSSL_CTX_free(static_cast<WOLFSSL_CTX*>(_ctx)); _ctx = nullptr; }
  transport().stop();
  _connected = false;
}

uint8_t SecureClient::connected() { return _connected && transport().connected(); }

#else  // !FREEINK_NET_WOLFSSL — inert stub so the SDK builds without wolfSSL.

int SecureClient::connect(const char* host, uint16_t port) {
  (void)host; (void)port;
  if (Serial) Serial.println("[SecureClient] TLS 1.3 unavailable: build with -DFREEINK_NET_WOLFSSL=1");
  return 0;
}
int SecureClient::connect(IPAddress ip, uint16_t port) { (void)ip; (void)port; return 0; }
size_t SecureClient::write(const uint8_t* buf, size_t size) { (void)buf; (void)size; return 0; }
int SecureClient::read(uint8_t* buf, size_t size) { (void)buf; (void)size; return -1; }
int SecureClient::available() { return 0; }
void SecureClient::stop() { transport().stop(); _connected = false; }
uint8_t SecureClient::connected() { return 0; }

#endif

bool hostResolves(const char* host) {
  IPAddress ip;
  if (Network.hostByName(host, ip) == 1) return true;
  if (Serial) Serial.printf("[SecureNet] DNS lookup failed: %s\n", host);
  return false;
}

// --- transport-agnostic single-byte helpers (shared) ---
size_t SecureClient::write(uint8_t b) { return write(&b, 1); }
int SecureClient::read() {
  uint8_t b;
  return read(&b, 1) == 1 ? b : -1;
}
int SecureClient::peek() { return -1; }
void SecureClient::flush() {}

}  // namespace freeink
