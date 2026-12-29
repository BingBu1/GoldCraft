// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "settings_store.hpp"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace csol::scenario::custom
{
namespace detail
{
// A shared byte-oriented backend for the two typed stores. No callers may
// provide a relative path, arbitrary filename or unvalidated admin payload.
enum class Document { Gameplay, AmmoEnchant };
class SettingsWriter
{
public:
    // On first use the caller must supply validated defaults via Initialize.
    // No write is performed here, including for invalid existing contents.
    static std::unique_ptr<SettingsWriter> Open(const std::filesystem::path& gameDirectory,
        Document document, std::optional<std::string>& loaded, StoreError& error);
    bool Initialize(std::string defaults, StoreError& error);
    ~SettingsWriter();
    SettingsWriter(const SettingsWriter&) = delete;
    SettingsWriter& operator=(const SettingsWriter&) = delete;
    const std::filesystem::path& Path() const;
    std::uint64_t Revision() const;
    bool OwnerThread() const noexcept;
    std::uint64_t Submit(std::uint64_t expected, std::string bytes, StoreError& error);
    // The typed store attaches its candidate to the receipt only on success.
    std::optional<StoreResult> Poll();

private:
    struct State;
    explicit SettingsWriter(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};
}
}
