// Template storage. Phase 2/7. See docs/PLAN.md §7.6.
//
// Layout: /var/lib/faceid/<user>.tpl, root:root 0600.
// Format: magic + version header, model id + hash, then embeddings encrypted
// with XChaCha20-Poly1305 (libsodium). Data key sealed in the TPM
// (tpm2-tss) or stored in /etc/faceid/key (root-only).
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "faceid/opencv_pipeline.hpp"

namespace faceid::store {

inline constexpr std::string_view kTemplateDir = "/var/lib/faceid";
inline constexpr std::string_view kMagic = "FIDT";
inline constexpr std::uint16_t kFormatVersion = 1;

enum class StoreError { NotEnrolled, ModelMismatch, Corrupt, Io };

inline constexpr std::size_t kMaxLabels = 8;
inline constexpr std::size_t kMaxSamples = 32;

struct Label {
    std::string name;
    std::vector<Embedding> samples;
};

using Templates = std::vector<Label>;
using LoadResult = std::variant<Templates, StoreError>;

bool valid_account_name(std::string_view name);
bool valid_label(std::string_view name);

class TemplateStore {
public:
    TemplateStore(const std::filesystem::path& directory, const std::filesystem::path& key_file,
                  ModelFingerprint model);
    ~TemplateStore();
    TemplateStore(const TemplateStore&) = delete;
    TemplateStore& operator=(const TemplateStore&) = delete;
    TemplateStore(TemplateStore&&) = delete;
    TemplateStore& operator=(TemplateStore&&) = delete;

    // Creates a new key once. An existing key is never replaced.
    static void initialize_key(const std::filesystem::path& key_file);

    LoadResult load(std::string_view user) const;
    std::optional<StoreError> save(std::string_view user, const Templates& templates) const;
    std::optional<StoreError> remove(std::string_view user) const;

private:
    int directory_fd_ = -1;
    std::array<unsigned char, 32> key_{};
    ModelFingerprint model_;
};

}  // namespace faceid::store
