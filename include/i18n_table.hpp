#ifndef TAURIEL_I18N_TABLE_HPP
#define TAURIEL_I18N_TABLE_HPP

#include <QString>

namespace tauriel::i18n {

// Translation lookup behind config.cpp's TableTranslator. Returns a null
// QString for an unknown language code or a string without a row, which
// makes Qt fall back to the English source text.
QString Lookup(const QString& code, const char* context,
               const char* source_text);

// True for the codes this build ships translations for.
bool KnownCode(const QString& code);

}  // namespace tauriel::i18n

#endif  // TAURIEL_I18N_TABLE_HPP
