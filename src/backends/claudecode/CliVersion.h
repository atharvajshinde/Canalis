// Version parsing and the minimum `claude` CLI version Canalis supports.
#pragma once

#include <QString>

#include <compare>
#include <optional>

namespace canalis::claudecode {

struct CliVersion {
    int major = 0;
    int minor = 0;
    int patch = 0;
    auto operator<=>(const CliVersion &) const = default;

    // Accepts "2.1.341", "2.1.341 (Claude Code)", "v2.1.0-beta". nullopt if no x.y.z found.
    static std::optional<CliVersion> parse(const QString &text);
    QString toString() const;
};

// Oldest version we have verified the protocol against. Raise it when fixtures are re-recorded.
inline constexpr CliVersion kMinimumCliVersion{2, 1, 0};

} // namespace canalis::claudecode
