#include "core/I18n.h"

#include "core/Log.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QTranslator>
#include <algorithm>
#include <memory>

namespace obscam::i18n {
namespace {

constexpr const char *kLogCategory = "i18n";

QString g_translationsDir;
QString g_activeLanguage = QStringLiteral("en");
QVector<LanguageOption> g_available;
std::unique_ptr<QTranslator> g_qtTranslator;
std::unique_ptr<QTranslator> g_appTranslator;

QString normalizeLocaleTag(QString tag)
{
    tag = tag.trimmed();
    tag.replace(QLatin1Char('-'), QLatin1Char('_'));
    return tag;
}

bool hasCatalog(const QString &code)
{
    for (const auto &opt : g_available) {
        if (opt.code.compare(code, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

QString canonicalCatalogCode(const QString &code)
{
    for (const auto &opt : g_available) {
        if (opt.code.compare(code, Qt::CaseInsensitive) == 0) {
            return opt.code;
        }
    }
    return {};
}

QString matchSingleTag(const QString &rawTag)
{
    const QString norm = normalizeLocaleTag(rawTag);
    if (norm.isEmpty()) {
        return {};
    }
    if (const QString exact = canonicalCatalogCode(norm); !exact.isEmpty()) {
        return exact;
    }

    const QStringList parts = norm.split(QLatin1Char('_'), Qt::SkipEmptyParts);
    if (parts.isEmpty()) {
        return {};
    }
    const QString lang = parts.first().toLower();
    if (lang == QLatin1String("en")) {
        return QStringLiteral("en");
    }

    // Handle Simplified vs Traditional Chinese script/region tags explicitly.
    if (lang == QLatin1String("zh")) {
        for (int i = 1; i < parts.size(); ++i) {
            const QString p = parts[i].toLower();
            if (p == QLatin1String("hant") || p == QLatin1String("tw")
                || p == QLatin1String("hk") || p == QLatin1String("mo")) {
                if (const QString tw = canonicalCatalogCode(QStringLiteral("zh_TW")); !tw.isEmpty()) {
                    return tw;
                }
            }
            if (p == QLatin1String("hans") || p == QLatin1String("cn") || p == QLatin1String("sg")) {
                if (const QString cn = canonicalCatalogCode(QStringLiteral("zh_CN")); !cn.isEmpty()) {
                    return cn;
                }
            }
        }
        if (const QString cn = canonicalCatalogCode(QStringLiteral("zh_CN")); !cn.isEmpty()) {
            return cn;
        }
    }

    // Language + region without script subtag (e.g. pt_Latn_BR -> pt_BR).
    if (parts.size() >= 3) {
        const QString langRegion = lang + QLatin1Char('_') + parts.last().toUpper();
        if (const QString m = canonicalCatalogCode(langRegion); !m.isEmpty()) {
            return m;
        }
    }

    // Bare primary language (e.g. ja_JP -> ja).
    if (const QString primary = canonicalCatalogCode(lang); !primary.isEmpty()) {
        return primary;
    }

    // First catalog sharing the same primary language prefix.
    for (const auto &opt : g_available) {
        if (opt.code.section(QLatin1Char('_'), 0, 0).compare(lang, Qt::CaseInsensitive) == 0) {
            return opt.code;
        }
    }
    return {};
}

void scanCatalogs(const QString &dirPath)
{
    g_available.clear();
    g_available.push_back(LanguageOption{QStringLiteral("en"), QStringLiteral("English"), true});

    const QDir dir(dirPath);
    if (!dir.exists()) {
        return;
    }
    const QStringList files = dir.entryList({QStringLiteral("obscam_*.qm")}, QDir::Files, QDir::Name);
    for (const QString &file : files) {
        const QString stem = QFileInfo(file).completeBaseName(); // obscam_zh_CN
        const QString code = stem.mid(7);
        if (code.isEmpty() || hasCatalog(code)) {
            continue;
        }
        g_available.push_back(LanguageOption{code, nativeNameForCode(code), false});
    }
    if (g_available.size() > 2) {
        std::sort(g_available.begin() + 1, g_available.end(),
                  [](const LanguageOption &a, const LanguageOption &b) {
                      return a.code.compare(b.code, Qt::CaseInsensitive) < 0;
                  });
    }
}

bool loadQtBaseTranslator(QTranslator &tr, const QString &dir, const QString &code)
{
    if (tr.load(QStringLiteral("qtbase_%1").arg(code), dir)) {
        return true;
    }
    const QString primary = code.section(QLatin1Char('_'), 0, 0);
    if (!primary.isEmpty() && primary != code && tr.load(QStringLiteral("qtbase_%1").arg(primary), dir)) {
        return true;
    }
    return false;
}

} // namespace

QString nativeNameForCode(const QString &code)
{
    const QString norm = normalizeLocaleTag(code);
    if (norm.compare(QLatin1String("en"), Qt::CaseInsensitive) == 0) return QStringLiteral("English");
    if (norm.compare(QLatin1String("zh_CN"), Qt::CaseInsensitive) == 0) return QStringLiteral("简体中文");
    if (norm.compare(QLatin1String("zh_TW"), Qt::CaseInsensitive) == 0) return QStringLiteral("繁體中文");
    if (norm.compare(QLatin1String("ja"), Qt::CaseInsensitive) == 0) return QStringLiteral("日本語");
    if (norm.compare(QLatin1String("ko"), Qt::CaseInsensitive) == 0) return QStringLiteral("한국어");
    if (norm.compare(QLatin1String("fr"), Qt::CaseInsensitive) == 0) return QStringLiteral("Français");
    if (norm.compare(QLatin1String("de"), Qt::CaseInsensitive) == 0) return QStringLiteral("Deutsch");
    if (norm.compare(QLatin1String("es"), Qt::CaseInsensitive) == 0) return QStringLiteral("Español");
    if (norm.compare(QLatin1String("pt_BR"), Qt::CaseInsensitive) == 0) return QStringLiteral("Português (Brasil)");
    if (norm.compare(QLatin1String("ru"), Qt::CaseInsensitive) == 0) return QStringLiteral("Русский");
    const QLocale loc(norm);
    const QString native = loc.nativeLanguageName();
    return native.isEmpty() ? norm : native;
}

void initialize(QCoreApplication &app, const QString &baseDir, const QString &configuredLanguage)
{
    g_translationsDir = QDir(baseDir).absoluteFilePath(QStringLiteral("data/translations"));
    scanCatalogs(g_translationsDir);

    g_activeLanguage = resolveLanguage(configuredLanguage);
    QLocale::setDefault(QLocale(g_activeLanguage));

    if (g_appTranslator) {
        app.removeTranslator(g_appTranslator.get());
        g_appTranslator.reset();
    }
    if (g_qtTranslator) {
        app.removeTranslator(g_qtTranslator.get());
        g_qtTranslator.reset();
    }

    bool qtLoaded = false;
    bool appLoaded = false;
    if (g_activeLanguage != QLatin1String("en")) {
        auto qtTr = std::make_unique<QTranslator>();
        if (loadQtBaseTranslator(*qtTr, g_translationsDir, g_activeLanguage)) {
            app.installTranslator(qtTr.get());
            g_qtTranslator = std::move(qtTr);
            qtLoaded = true;
        }
        auto appTr = std::make_unique<QTranslator>();
        if (appTr->load(QStringLiteral("obscam_%1").arg(g_activeLanguage), g_translationsDir)) {
            app.installTranslator(appTr.get());
            g_appTranslator = std::move(appTr);
            appLoaded = true;
        }
    }

    Log::info(kLogCategory, QStringLiteral("Language: configured='%1' resolved='%2' (catalogs=%3, appQm=%4, qtbaseQm=%5)")
                                .arg(configuredLanguage, g_activeLanguage)
                                .arg(g_available.size())
                                .arg(appLoaded ? 1 : 0)
                                .arg(qtLoaded ? 1 : 0));
}

QString translationsDir()
{
    return g_translationsDir;
}

QVector<LanguageOption> availableLanguages()
{
    if (g_available.isEmpty()) {
        return {LanguageOption{QStringLiteral("en"), QStringLiteral("English"), true}};
    }
    return g_available;
}

QString resolveLanguage(const QString &configuredLanguage)
{
    if (g_available.isEmpty()) {
        return QStringLiteral("en");
    }
    const QString pref = configuredLanguage.trimmed();
    if (!pref.isEmpty() && pref.compare(QLatin1String("auto"), Qt::CaseInsensitive) != 0) {
        if (const QString m = matchSingleTag(pref); !m.isEmpty()) {
            return m;
        }
        return QStringLiteral("en");
    }
    const QStringList uiLangs = QLocale::system().uiLanguages();
    for (const QString &tag : uiLangs) {
        if (const QString m = matchSingleTag(tag); !m.isEmpty()) {
            return m;
        }
    }
    return QStringLiteral("en");
}

QString activeLanguage()
{
    return g_activeLanguage;
}

QString activeObsLocale()
{
    const QString norm = normalizeLocaleTag(g_activeLanguage);
    if (norm.isEmpty() || norm.compare(QLatin1String("en"), Qt::CaseInsensitive) == 0) {
        return QStringLiteral("en-US");
    }
    if (norm.compare(QLatin1String("ja"), Qt::CaseInsensitive) == 0) return QStringLiteral("ja-JP");
    if (norm.compare(QLatin1String("ko"), Qt::CaseInsensitive) == 0) return QStringLiteral("ko-KR");
    if (norm.compare(QLatin1String("de"), Qt::CaseInsensitive) == 0) return QStringLiteral("de-DE");
    if (norm.compare(QLatin1String("fr"), Qt::CaseInsensitive) == 0) return QStringLiteral("fr-FR");
    if (norm.compare(QLatin1String("es"), Qt::CaseInsensitive) == 0) return QStringLiteral("es-ES");
    if (norm.compare(QLatin1String("ru"), Qt::CaseInsensitive) == 0) return QStringLiteral("ru-RU");
    QString tag = norm;
    tag.replace(QLatin1Char('_'), QLatin1Char('-'));
    return tag;
}

} // namespace obscam::i18n
