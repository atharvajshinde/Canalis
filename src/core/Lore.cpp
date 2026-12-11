#include "Lore.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

namespace canalis {

Lore &Lore::instance()
{
    static Lore lore;
    return lore;
}

bool Lore::load(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("cannot read %1: %2").arg(path, file.errorString());
        return false;
    }
    return loadJson(file.readAll(), error);
}

bool Lore::loadJson(const QByteArray &json, QString *error)
{
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (!doc.isObject()) {
        if (error)
            *error = QStringLiteral("lore names: ") + parseError.errorString();
        return false;
    }
    m_names.clear();
    const QJsonObject models = doc.object().value(QLatin1String("models")).toObject();
    for (auto it = models.begin(); it != models.end(); ++it) {
        const QString name = it.value().toString().trimmed();
        if (!name.isEmpty())
            m_names.insert(it.key(), name);
    }
    return true;
}

QString Lore::name(const QString &modelId) const
{
    return m_enabled ? m_names.value(modelId) : QString();
}

QString Lore::display(const QString &modelId, const QString &fallback) const
{
    const QString lore = name(modelId);
    if (!lore.isEmpty())
        return lore;
    return fallback.isEmpty() ? modelId : fallback;
}

} // namespace canalis
