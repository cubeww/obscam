#pragma once

#include <QString>
#include <QVector>

class QCoreApplication;

namespace obscam::i18n {

struct LanguageOption {
    QString code;        // e.g. "en", "zh_CN"
    QString nativeName;  // e.g. "English", "简体中文"
    bool builtIn = false;
};

// Scans <baseDir>/data/translations for obscam_*.qm catalogs, resolves
// configuredLanguage ("auto" or empty follows QLocale::system().uiLanguages(),
// falling back to "en"), sets QLocale::setDefault, and installs matching
// qtbase_<lang>.qm + obscam_<lang>.qm translators on app.
void initialize(QCoreApplication &app, const QString &baseDir, const QString &configuredLanguage);

// Directory scanned for external/staged .qm catalogs (<baseDir>/data/translations).
QString translationsDir();

// Available concrete languages (always starts with built-in "en", followed by
// discovered obscam_<code >.qm catalogs sorted by code).
QVector<LanguageOption> availableLanguages();

// Resolves a configured language preference ("auto", "", "en", "zh_CN", ...)
// to an installed concrete language code (never "auto").
QString resolveLanguage(const QString &configuredLanguage);

// Concrete language code currently loaded in this process (e.g. "en", "zh_CN").
QString activeLanguage();

// OBS Studio hyphenated locale tag matching activeLanguage() (e.g. "en-US", "zh-CN").
QString activeObsLocale();

// Human-readable native label for a concrete language code.
QString nativeNameForCode(const QString &code);

} // namespace obscam::i18n
