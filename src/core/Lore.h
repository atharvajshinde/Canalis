// In-world model names from lore/models.json ("claude-opus-5-5" -> "Entropy 5.5").
// Only for display: the real ID always goes to the CLI, logs and errors. Off switch: setEnabled.
#pragma once

#include <QHash>
#include <QString>

namespace canalis {

class Lore {
public:
    // The app-wide names (loaded once at startup).
    static Lore &instance();

    // Read the JSON file. On failure the names stay empty and `error` says why.
    bool load(const QString &path, QString *error = nullptr);
    bool loadJson(const QByteArray &json, QString *error = nullptr);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled) { m_enabled = enabled; }

    // The lore name of a model ID, or empty if there is none (or lore names are off).
    QString name(const QString &modelId) const;
    // What to show for a model: its lore name, else `fallback`, else the ID.
    QString display(const QString &modelId, const QString &fallback = {}) const;
    int count() const { return static_cast<int>(m_names.size()); }

private:
    QHash<QString, QString> m_names;
    bool m_enabled = true;
};

} // namespace canalis
