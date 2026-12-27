#include "core/secret_box.hpp"

#ifdef __SWITCH__
#include <borealis/core/logger.hpp>

#include <switch.h>

#include <algorithm>
#include <array>
#include <mutex>
#include <vector>
#endif

namespace twns::secret_box {

// "TWNS1:" and then in hex: counter (16 bytes), the locked text, HMAC-SHA256 of both.
static constexpr const char* MARK = "TWNS1:";

bool isSealed(const std::string& text) { return text.rfind(MARK, 0) == 0; }

#ifdef __SWITCH__

namespace {

constexpr size_t BLOCK = 16;
using Block = std::array<u8, BLOCK>;
using Bytes = std::vector<u8>;

struct Keys {
    Block cipher, mac;
};

// Any fixed numbers do: they only make the keys of TWNS differ from those of other programs.
constexpr Block KEK_SOURCE = {'T', 'W', 'N', 'S', ' ', 'l', 'o', 'g', 'i', 'n', ' ', 'k', 'e', 'k', ' ', '1'};
constexpr Block KEY_SOURCE = {'T', 'W', 'N', 'S', ' ', 'l', 'o', 'g', 'i', 'n', ' ', 'k', 'e', 'y', ' ', '1'};
constexpr Block CIPHER_LABEL = {'T', 'W', 'N', 'S', ' ', 'c', 'i', 'p', 'h', 'e', 'r', ' ', ' ', ' ', ' ', '1'};
constexpr Block MAC_LABEL = {'T', 'W', 'N', 'S', ' ', 'm', 'a', 'c', ' ', ' ', ' ', ' ', ' ', ' ', ' ', '1'};
constexpr u32 OF_THIS_CONSOLE = 1;  // bit 0 of the option: from the console's own secret, not the one of all consoles

// The key itself never leaves the processor's safe; two sums made with it are the keys here.
Result ask(Keys& keys) {
    Result rc = splCryptoInitialize();
    if (R_FAILED(rc)) return rc;
    Block kek;
    rc = splCryptoGenerateAesKek(KEK_SOURCE.data(), 0, OF_THIS_CONSOLE, kek.data());
    u32 slot = 0;
    if (R_SUCCEEDED(rc) && R_SUCCEEDED(rc = splCryptoLockAesEngine(&slot))) {
        rc = splCryptoLoadAesKey(kek.data(), KEY_SOURCE.data(), slot);
        if (R_SUCCEEDED(rc)) rc = splCryptoComputeCmac(CIPHER_LABEL.data(), BLOCK, slot, keys.cipher.data());
        if (R_SUCCEEDED(rc)) rc = splCryptoComputeCmac(MAC_LABEL.data(), BLOCK, slot, keys.mac.data());
        splCryptoUnlockAesEngine(slot);
    }
    splCryptoExit();
    return rc;
}

/// The console's keys, asked for once; nullptr when it does not give them.
const Keys* keys() {
    static std::mutex mutex;
    static Keys made;
    static bool have = false, asked = false;
    std::lock_guard<std::mutex> lock(mutex);
    if (have || asked) return have ? &made : nullptr;
    asked = true;
    constexpr int TRIES = 5;  // all the places for keys may be taken for a moment
    Result rc = 0;
    for (int i = 0; i < TRIES && !have; i++) {
        if (i) svcSleepThread(50'000'000);
        have = R_SUCCEEDED(rc = ask(made));
    }
    if (have) brls::Logger::info("secret box: the console gave its key");
    else brls::Logger::warning("secret box: no key from the console ({:#x}), logins stay unlocked", rc);
    return have ? &made : nullptr;
}

std::string toHex(const Bytes& bytes) {
    constexpr const char* DIGITS = "0123456789abcdef";
    std::string out;
    for (u8 b : bytes) out += {DIGITS[b >> 4], DIGITS[b & 15]};
    return out;
}

bool fromHex(const std::string& text, size_t from, Bytes& out) {
    auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    for (; from + 1 < text.size(); from += 2) {
        const int high = digit(text[from]), low = digit(text[from + 1]);
        if (high < 0 || low < 0) return false;
        out.push_back((u8)(high << 4 | low));
    }
    return true;
}

void crypt(const Keys& k, const u8* counter, u8* data, size_t size) {
    Aes128CtrContext context;
    aes128CtrContextCreate(&context, k.cipher.data(), counter);
    aes128CtrCrypt(&context, data, data, size);
}

}  // namespace

std::string seal(const std::string& text) {
    const Keys* k = keys();
    if (!k) return "";
    Bytes bytes(BLOCK + text.size() + SHA256_HASH_SIZE);
    randomGet(bytes.data(), BLOCK);
    std::copy(text.begin(), text.end(), bytes.begin() + BLOCK);
    crypt(*k, bytes.data(), bytes.data() + BLOCK, text.size());
    hmacSha256CalculateMac(bytes.data() + BLOCK + text.size(), k->mac.data(), BLOCK, bytes.data(), BLOCK + text.size());
    const std::string sealed = MARK + toHex(bytes);
    return open(sealed) == text ? sealed : "";
}

std::string open(const std::string& sealed) {
    Bytes bytes;
    if (!isSealed(sealed) || !fromHex(sealed, std::char_traits<char>::length(MARK), bytes) || bytes.size() < BLOCK + SHA256_HASH_SIZE) return "";
    const Keys* k = keys();
    if (!k) return "";
    const size_t body = bytes.size() - SHA256_HASH_SIZE;
    u8 mac[SHA256_HASH_SIZE];
    hmacSha256CalculateMac(mac, k->mac.data(), BLOCK, bytes.data(), body);
    if (!std::equal(mac, mac + SHA256_HASH_SIZE, bytes.begin() + body)) return "";
    crypt(*k, bytes.data(), bytes.data() + BLOCK, body - BLOCK);
    return std::string(bytes.begin() + BLOCK, bytes.begin() + body);
}

#else

std::string seal(const std::string&) { return ""; }
std::string open(const std::string&) { return ""; }

#endif

}  // namespace twns::secret_box
