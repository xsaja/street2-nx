// The game's text tables (locale.big: FEENG.loc, FESP.loc and so on for the menus, MCENG.loc, MCSP.loc... for the saves)
// as the Switch shows them: "Xbox" goes from the save messages, and START is the + button. A table finds its strings by
// their offsets, so each is changed where it stands: the new text is never longer, and zeros fill what it leaves.
// locale.big: a BIGF archive, not packed (big endian: +8 the count, then each file's offset, size and name).
// A .loc: a "LOCH" header (+0x10 the first table's offset), then "LOCL": tag, size, 0, count, count offsets from its
// start, and the strings, UTF-16LE with a 0 at the end.
#include <cctype>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <vector>

#include "core/log.h"

namespace host {
bool ButtonsByName();
}

namespace street2 {
namespace {

struct Change {
    const char16_t *from, *to;
};
constexpr Change kChanges[] = {
    // the space inside "hard disk" is a hard one in the game's tables
    {u"Your Xbox doesn't have enough", u"There are not enough"},
    {u"your Xbox console", u"your console"},
    {u"Xbox hard\u00A0disk", u"SD\u00A0card"},
    {u"press START", u"press +"},
    {u"PRESS START", u"PRESS +"},
    // Spanish, of Spain and of Mexico
    {u"Xbox no tiene suficientes", u"No hay suficientes"},
    {u"la consola Xbox", u"la consola"},
    {u"disco\u00A0de\u00A0memoria de Xbox", u"tarjeta\u00A0SD"},
    {u"pulsa el botón START", u"pulsa el botón +"},
    {u"presionar START", u"presionar +"},
    {u"PRESIONAR START", u"PRESIONAR +"},
    // French
    {u"La Xbox ne comporte pas assez de", u"Il n'y a pas assez de"},
    {u"la console Xbox", u"la console"},
    {u"Disque\u00A0dur Xbox", u"Carte\u00A0SD"},
    {u"le bouton START", u"le bouton +"},
    {u"appuyer sur START", u"appuyer sur +"},
    {u"APPUYER SUR START", u"APPUYER SUR +"},
    // German
    {u"Die Xbox hat nicht genügend", u"Es gibt nicht genügend"},
    {u"die Xbox-Konsole", u"die Konsole"},
    {u"Xbox-Festplatte", u"SD-Karte"},
    {u"START drücken", u"+ drücken"},
    {u"START DRÜCKEN", u"+ DRÜCKEN"},
    // Italian
    {u"Xbox non dispone di sufficienti", u"Non ci sono sufficienti"},
    {u"Non spegnere Xbox", u"Non spegnere"},
    {u"disco\u00A0rigido Xbox", u"scheda\u00A0SD"},
    {u"premi START", u"premi +"},
    {u"IL TASTO START", u"IL TASTO +"},
    // Dutch
    {u"Je Xbox heeft onvoldoende", u"Er zijn onvoldoende"},
    {u"je Xbox-console", u"je console"},
    {u"de Xbox-console", u"de console"},
    {u"Vaste\u00A0schijf van Xbox", u"SD-kaart"},
    {u"de START-toets", u"de +-toets"},
    {u"druk op START", u"druk op +"},
    {u"DRUK OP START", u"DRUK OP +"},
    // how to start juggling: a match's buttons go by position, and the Switch has X where the Xbox has Y
    {u"press Y to begin", u"press X to begin"},
    {u"presionar Y para", u"presionar X para"},
    {u"presiona Y para", u"presiona X para"},
    {u"appuie sur Y pour", u"appuie sur X pour"},
    {u"drücke die Y-Taste", u"drücke die X-Taste"},
    {u"il pulsante Y per", u"il pulsante X per"},
    {u"druk op Y om", u"druk op X om"},
};

// the button that a menu's text names, where face_buttons = "position" has another letter in that place
constexpr Change kByPosition[] = {
    {u"Press the A Button", u"Press the B Button"}, {u"Oprima el Botón A", u"Oprima el Botón B"},
};

uint32_t U32(std::span<const uint8_t> d, size_t o) {
    uint32_t v;
    std::memcpy(&v, d.data() + o, 4);
    return v;
}

uint32_t Big32(std::span<const uint8_t> d, size_t o) { return __builtin_bswap32(U32(d, o)); }

void PatchTable(const std::string& name, std::span<uint8_t> d) {
    if (d.size() < 0x24 || std::memcmp(d.data(), "LOCH", 4) != 0) return;
    const size_t table = U32(d, 0x10);
    if (table > d.size() - 16 || std::memcmp(d.data() + table, "LOCL", 4) != 0) return;
    const size_t size = U32(d, table + 4), count = U32(d, table + 12);
    if (size > d.size() - table || size < 16 || count > (size - 16) / 4) return;
    int changed = 0;
    for (size_t k = 0; k < count; k++) {
        const size_t at = U32(d, table + 16 + k * 4);
        if (at >= size) continue;
        std::u16string s;
        for (size_t p = at; p + 1 < size; p += 2) {
            const char16_t c = char16_t(d[table + p] | d[table + p + 1] << 8);
            if (!c) break;
            s += c;
        }
        const size_t length = s.size();
        const std::u16string before = s;
        for (const Change& c : kChanges) {
            const size_t i = s.find(c.from);
            if (i != std::u16string::npos) s.replace(i, std::char_traits<char16_t>::length(c.from), c.to);
        }
        if (!host::ButtonsByName()) {
            for (const Change& c : kByPosition) {
                const size_t i = s.find(c.from);
                if (i != std::u16string::npos) s.replace(i, std::char_traits<char16_t>::length(c.from), c.to);
            }
        }
        if (s == before || s.size() > length) continue;
        changed++;
        s.resize(length, u'\0');
        for (size_t i = 0; i < length; i++) {
            d[table + at + i * 2] = uint8_t(s[i]);
            d[table + at + i * 2 + 1] = uint8_t(s[i] >> 8);
        }
    }
    if (changed) LOGR("text: %s, %d of %zu strings changed", name.c_str(), changed, count);
}

}  // namespace

void PatchText(const std::string& name, std::vector<uint8_t>& d) {
    std::string lower = name;
    for (char& c : lower) c = char(std::tolower(uint8_t(c)));
    if (lower != "locale.big" || d.size() < 16 || std::memcmp(d.data(), "BIGF", 4) != 0) return;
    size_t o = 16;
    for (uint32_t n = Big32(d, 8); n && o + 8 < d.size(); n--) {
        const size_t at = Big32(d, o), size = Big32(d, o + 4);
        std::string file;
        for (o += 8; o < d.size() && d[o]; o++) file += char(d[o]);
        o++;
        if (at <= d.size() && size <= d.size() - at) PatchTable(file, std::span(d).subspan(at, size));
    }
}

}  // namespace street2
