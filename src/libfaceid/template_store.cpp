#include <fcntl.h>
#include <sodium.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <cerrno>
#include <cmath>
#include <span>
#include <stdexcept>
#include <utility>

#include "faceid/store.hpp"

namespace faceid::store {
namespace {

using Bytes = std::vector<unsigned char>;
constexpr std::string_view kModelId = "yunet-sface";
constexpr std::size_t kNameLimit = 32;
constexpr std::size_t kNonceSize = crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
constexpr std::size_t kTagSize = crypto_aead_xchacha20poly1305_ietf_ABYTES;
constexpr std::size_t kDigestOffset = kMagic.size() + 2 + kModelId.size();
constexpr std::size_t kNonceOffset = kDigestOffset + ModelFingerprint{}.size();
constexpr std::size_t kHeaderSize = kNonceOffset + kNonceSize;
constexpr std::size_t kMaxPlaintext =
    1 + kMaxLabels * (2 + kNameLimit + kMaxSamples * kSFaceDimensions * sizeof(float));
constexpr std::size_t kMaxFileSize = kHeaderSize + kMaxPlaintext + kTagSize;

class Fd {
public:
    explicit Fd(int fd) : fd_(fd) {}
    ~Fd() {
        if (fd_ >= 0) {
            close(fd_);
        }
    }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    Fd(Fd&&) = delete;
    Fd& operator=(Fd&&) = delete;
    int get() const { return fd_; }
    int release() { return std::exchange(fd_, -1); }

private:
    int fd_;
};

struct SecretBytes {
    Bytes bytes;
    ~SecretBytes() {
        if (!bytes.empty()) {
            sodium_memzero(bytes.data(), bytes.size());
        }
    }
};

bool account_character(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '-';
}

bool private_file(int fd, struct stat& info, bool allow_read_only = false) {
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_uid != geteuid() ||
        info.st_nlink != 1) {
        return false;
    }
    const auto mode = info.st_mode & 0777U;
    return mode == 0600U || (allow_read_only && mode == 0400U);
}

bool safe_directory(int fd, bool private_only) {
    struct stat info{};
    const auto forbidden = private_only ? 0077U : 0022U;
    return fstat(fd, &info) == 0 && S_ISDIR(info.st_mode) && info.st_uid == geteuid() &&
           (info.st_mode & forbidden) == 0;
}

bool read_exact(int fd, std::span<unsigned char> output) {
    while (!output.empty()) {
        const auto count = read(fd, output.data(), output.size());
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return false;
        }
        output = output.subspan(static_cast<std::size_t>(count));
    }
    return true;
}

bool write_exact(int fd, std::span<const unsigned char> input) {
    while (!input.empty()) {
        const auto count = write(fd, input.data(), input.size());
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return false;
        }
        input = input.subspan(static_cast<std::size_t>(count));
    }
    return true;
}

bool sync_file(int fd) {
    int result = 0;
    do {
        result = fsync(fd);
    } while (result < 0 && errno == EINTR);
    return result == 0;
}

bool publish(int directory, const std::string& filename, std::span<const unsigned char> bytes,
             bool replace) {
    std::array<unsigned char, 16> random{};
    randombytes_buf(random.data(), random.size());
    std::array<char, 33> hex{};
    sodium_bin2hex(hex.data(), hex.size(), random.data(), random.size());
    const auto temporary = std::string(".faceid-") + hex.data();
    const Fd file(openat(directory, temporary.c_str(),
                         O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_EXCL, 0600));
    if (file.get() < 0) {
        return false;
    }
    bool published = false;
    if (fchmod(file.get(), 0600) == 0 && write_exact(file.get(), bytes) && sync_file(file.get())) {
        // The key uses linkat so an existing key cannot be replaced.
        published = replace
                        ? renameat(directory, temporary.c_str(), directory, filename.c_str()) == 0
                        : linkat(directory, temporary.c_str(), directory, filename.c_str(), 0) == 0;
    }
    if (!replace || !published) {
        if (unlinkat(directory, temporary.c_str(), 0) != 0) {
            return false;
        }
    }
    return published && sync_file(directory);
}

Bytes header_for(const ModelFingerprint& model) {
    Bytes header(kHeaderSize);
    std::ranges::copy(kMagic, header.begin());
    std::span fields(header);
    fields[kMagic.size()] = static_cast<unsigned char>(kFormatVersion & 0xffU);
    fields[kMagic.size() + 1] = static_cast<unsigned char>(kFormatVersion >> 8U);
    std::ranges::copy(kModelId, fields.subspan(kMagic.size() + 2).begin());
    std::ranges::copy(model, fields.subspan(kDigestOffset).begin());
    return header;
}

Bytes associated_data(std::span<const unsigned char> header, std::string_view user) {
    Bytes data(header.begin(), header.end());
    data.insert(data.end(), user.begin(), user.end());
    return data;
}

bool encode_samples(const Templates& templates, Bytes& plain) {
    if (templates.empty() || templates.size() > kMaxLabels) {
        return false;
    }
    plain.reserve(kMaxPlaintext);
    plain.push_back(static_cast<unsigned char>(templates.size()));
    std::vector<std::string_view> labels;
    for (const auto& label : templates) {
        if (!valid_label(label.name) || std::ranges::find(labels, label.name) != labels.end() ||
            label.samples.empty() || label.samples.size() > kMaxSamples) {
            return false;
        }
        labels.push_back(label.name);
        plain.push_back(static_cast<unsigned char>(label.name.size()));
        plain.insert(plain.end(), label.name.begin(), label.name.end());
        plain.push_back(static_cast<unsigned char>(label.samples.size()));
        for (const auto& embedding : label.samples) {
            if (embedding.size() != kSFaceDimensions) {
                return false;
            }
            double norm_squared = 0.0;
            for (const float value : embedding.values()) {
                norm_squared += static_cast<double>(value) * static_cast<double>(value);
                const auto bits = std::bit_cast<std::uint32_t>(value);
                for (unsigned int shift = 0; shift < 32; shift += 8) {
                    plain.push_back(static_cast<unsigned char>((bits >> shift) & 0xffU));
                }
            }
            if (!(norm_squared >= 0.99 && norm_squared <= 1.01)) {
                return false;
            }
        }
    }
    return true;
}

LoadResult decode_samples(std::span<const unsigned char> plain) {
    if (plain.empty() || plain.front() == 0 || plain.front() > kMaxLabels) {
        return StoreError::Corrupt;
    }
    const std::size_t count = plain.front();
    plain = plain.subspan(1);
    Templates templates;
    for (std::size_t label_index = 0; label_index < count; ++label_index) {
        if (plain.empty() || plain.size() < 2U + plain.front()) {
            return StoreError::Corrupt;
        }
        const auto name_bytes = plain.subspan(1, plain.front());
        std::string name(name_bytes.begin(), name_bytes.end());
        plain = plain.subspan(name_bytes.size() + 1);
        const std::size_t samples = plain.front();
        plain = plain.subspan(1);
        if (!valid_label(name) || samples == 0 || samples > kMaxSamples ||
            plain.size() < samples * kSFaceDimensions * sizeof(float) ||
            std::ranges::any_of(templates,
                                [&](const Label& label) { return label.name == name; })) {
            return StoreError::Corrupt;
        }
        auto& label = templates.emplace_back(Label{.name = std::move(name), .samples = {}});
        for (std::size_t index = 0; index < samples; ++index) {
            std::array<float, kSFaceDimensions> values{};
            double norm_squared = 0.0;
            for (auto& value : values) {
                std::uint32_t bits = 0;
                for (unsigned int shift = 0; shift < 32; shift += 8) {
                    bits |= static_cast<std::uint32_t>(plain.front()) << shift;
                    plain = plain.subspan(1);
                }
                value = std::bit_cast<float>(bits);
                norm_squared += static_cast<double>(value) * static_cast<double>(value);
            }
            if (!(norm_squared >= 0.99 && norm_squared <= 1.01)) {
                sodium_memzero(values.data(), sizeof(values));
                return StoreError::Corrupt;
            }
            label.samples.emplace_back(values);
            sodium_memzero(values.data(), sizeof(values));
        }
    }
    return plain.empty() ? LoadResult(std::move(templates)) : LoadResult(StoreError::Corrupt);
}

std::string template_file(std::string_view user) { return std::string(user) + ".tpl"; }

}  // namespace

bool valid_account_name(std::string_view name) {
    return !name.empty() && name.size() <= kNameLimit && name.front() != '-' &&
           std::ranges::all_of(name, account_character);
}

bool valid_label(std::string_view name) {
    return !name.empty() && name.size() <= kNameLimit &&
           std::ranges::all_of(name, account_character);
}

TemplateStore::TemplateStore(const std::filesystem::path& directory,
                             const std::filesystem::path& key_file, ModelFingerprint model)
    : model_(model) {
    if (sodium_init() < 0) {
        throw std::runtime_error("cannot initialize libsodium");
    }
    Fd store(open(directory.c_str(), O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
    if (store.get() < 0 || !safe_directory(store.get(), true)) {
        throw std::runtime_error("template directory must be owned by the daemon user and private");
    }
    const Fd key_file_fd(open(key_file.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK));
    struct stat info{};
    if (key_file_fd.get() < 0 || !private_file(key_file_fd.get(), info, true) ||
        info.st_size != static_cast<off_t>(key_.size()) || !read_exact(key_file_fd.get(), key_)) {
        sodium_memzero(key_.data(), key_.size());
        throw std::runtime_error("cannot load the private template key");
    }
    directory_fd_ = store.release();
}

TemplateStore::~TemplateStore() {
    sodium_memzero(key_.data(), key_.size());
    close(directory_fd_);
}

void TemplateStore::initialize_key(const std::filesystem::path& key_file) {
    if (sodium_init() < 0) {
        throw std::runtime_error("cannot initialize libsodium");
    }
    const auto parent = key_file.parent_path();
    const auto basename = key_file.filename().string();
    const Fd directory(open(parent.c_str(), O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
    if (directory.get() < 0 || !safe_directory(directory.get(), false) || basename.empty()) {
        throw std::runtime_error("cannot open private key directory");
    }
    SecretBytes key{.bytes = Bytes(crypto_aead_xchacha20poly1305_ietf_KEYBYTES)};
    crypto_aead_xchacha20poly1305_ietf_keygen(key.bytes.data());
    if (!publish(directory.get(), basename, key.bytes, false)) {
        throw std::runtime_error("cannot create template key (it may already exist)");
    }
}

LoadResult TemplateStore::load(std::string_view user) const {
    if (!valid_account_name(user)) {
        return StoreError::Io;
    }
    const Fd file(openat(directory_fd_, template_file(user).c_str(),
                         O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (file.get() < 0) {
        return errno == ENOENT ? StoreError::NotEnrolled : StoreError::Io;
    }
    struct stat info{};
    if (!private_file(file.get(), info) ||
        info.st_size < static_cast<off_t>(kHeaderSize + kTagSize) ||
        info.st_size > static_cast<off_t>(kMaxFileSize)) {
        return StoreError::Corrupt;
    }
    Bytes encrypted(static_cast<std::size_t>(info.st_size));
    if (!read_exact(file.get(), encrypted)) {
        return StoreError::Io;
    }
    const auto expected = header_for(model_);
    const auto header = std::span(encrypted).first<kHeaderSize>();
    if (!std::ranges::equal(header.first<kDigestOffset>(),
                            std::span(expected).first<kDigestOffset>())) {
        return StoreError::Corrupt;
    }
    if (!std::ranges::equal(header.subspan(kDigestOffset, model_.size()), model_)) {
        return StoreError::ModelMismatch;
    }
    const auto aad = associated_data(header, user);
    const auto ciphertext = std::span(encrypted).subspan(kHeaderSize);
    SecretBytes plaintext{.bytes = Bytes(ciphertext.size() - kTagSize)};
    unsigned long long size = 0;
    if (crypto_aead_xchacha20poly1305_ietf_decrypt(
            plaintext.bytes.data(), &size, nullptr, ciphertext.data(), ciphertext.size(),
            aad.data(), aad.size(), header.last<kNonceSize>().data(), key_.data()) != 0 ||
        size != plaintext.bytes.size()) {
        return StoreError::Corrupt;
    }
    return decode_samples(plaintext.bytes);
}

std::optional<StoreError> TemplateStore::save(std::string_view user,
                                              const Templates& templates) const {
    SecretBytes plaintext{.bytes = {}};
    if (!valid_account_name(user) || !encode_samples(templates, plaintext.bytes)) {
        return StoreError::Corrupt;
    }
    auto encrypted = header_for(model_);
    auto nonce = std::span(encrypted).last<kNonceSize>();
    randombytes_buf(nonce.data(), nonce.size());
    const auto aad = associated_data(encrypted, user);
    encrypted.resize(kHeaderSize + plaintext.bytes.size() + kTagSize);
    nonce = std::span(encrypted).subspan<kNonceOffset, kNonceSize>();
    auto ciphertext = std::span(encrypted).subspan(kHeaderSize);
    unsigned long long size = 0;
    if (crypto_aead_xchacha20poly1305_ietf_encrypt(ciphertext.data(), &size, plaintext.bytes.data(),
                                                   plaintext.bytes.size(), aad.data(), aad.size(),
                                                   nullptr, nonce.data(), key_.data()) != 0 ||
        size != ciphertext.size() ||
        !publish(directory_fd_, template_file(user), encrypted, true)) {
        return StoreError::Io;
    }
    return std::nullopt;
}

std::optional<StoreError> TemplateStore::remove(std::string_view user) const {
    if (!valid_account_name(user)) {
        return StoreError::Io;
    }
    if (unlinkat(directory_fd_, template_file(user).c_str(), 0) != 0) {
        return errno == ENOENT ? StoreError::NotEnrolled : StoreError::Io;
    }
    return sync_file(directory_fd_) ? std::nullopt : std::optional(StoreError::Io);
}

}  // namespace faceid::store
