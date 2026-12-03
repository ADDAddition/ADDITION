#include "addition/wallet_keys.hpp"

#include "addition/crypto.hpp"

#include <memory>
#include <stdexcept>
#include <vector>

#include <oqs/oqs.h>

namespace {

struct OqsSigDeleter {
    void operator()(OQS_SIG* sig) const noexcept {
        OQS_SIG_free(sig);
    }
};

// Wipes secret bytes on every exit, including exceptions. Declared after the
// buffer so this destructor runs before the vector frees its storage.
class SecretBufferCleanse {
public:
    explicit SecretBufferCleanse(std::vector<std::uint8_t>& secret) noexcept : secret_(secret) {}
    SecretBufferCleanse(const SecretBufferCleanse&) = delete;
    SecretBufferCleanse& operator=(const SecretBufferCleanse&) = delete;

    ~SecretBufferCleanse() {
        if (secret_.data() != nullptr && !secret_.empty()) {
            OQS_MEM_cleanse(secret_.data(), secret_.size());
        }
    }

private:
    std::vector<std::uint8_t>& secret_;
};

} // namespace

namespace addition {

WalletKeys generate_wallet_keys(const std::string& scheme) {
    SigScheme parsed = SigScheme::Unknown;
    if (!parse_sig_scheme(scheme, parsed) || !sig_scheme_allowed_strict(parsed)) {
        throw std::runtime_error("unknown scheme rejected in strict mode: " + scheme);
    }

    const char* oqs_name = sig_scheme_oqs_alg(parsed);
    std::unique_ptr<OQS_SIG, OqsSigDeleter> sig(OQS_SIG_new(oqs_name));
    if (!sig) {
        throw std::runtime_error(std::string("liboqs scheme unavailable: ") + sig_scheme_id(parsed));
    }

    std::vector<std::uint8_t> pub(sig->length_public_key, 0);
    std::vector<std::uint8_t> sec(sig->length_secret_key, 0);
    SecretBufferCleanse wipe_secret(sec);
    if (OQS_SIG_keypair(sig.get(), pub.data(), sec.data()) != OQS_SUCCESS) {
        throw std::runtime_error("liboqs key generation failed");
    }

    const auto public_key = bytes_to_hex(pub);
    const auto private_key = bytes_to_hex(sec);
    const auto address = hash_committed_address(parsed, pub);
    return WalletKeys{private_key, public_key, address, sig_scheme_id(parsed)};
}

} // namespace addition
