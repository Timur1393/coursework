#include "app.hpp"
#include <charconv>
#include <termios.h>
#include <unistd.h>
using namespace std;

namespace rental {
// Читает строку терминала с учётом секретного ввода и отмены.
string prompt(const string& label, bool secret, bool cancellable) {
    for (;;) {
        termios original{};
        bool hide = secret && isatty(STDIN_FILENO);
        if (hide) {
            if (tcgetattr(0, &original))
                throw Error("Ошибка ввода пароля");
            auto hidden = original;
            hidden.c_lflag &= ~static_cast<tcflag_t>(ECHO);
            if (tcsetattr(0, TCSANOW, &hidden))
                throw Error("Ошибка скрытия пароля");
        }
        cout << label << ": " << flush;
        string s;
        bool ok = bool(getline(cin, s));
        if (hide) {
            tcsetattr(0, TCSANOW, &original);
            cout << '\n';
        }
        if (!ok)
            throw End{};
        if (cancellable && !secret && (s == "Отмена" || s == "Выход")) {
            if (choose("Отменить ввод", "Да", "Нет", false) == "Да") {
                if (s == "Выход")
                    throw End{};
                throw Error("Операция отменена");
            }
            continue;
        }
        return s;
    }
}

// Проверяем символы UTF-8 и отклоняем суррогаты, избыточные кодировки и управляющие коды.
// Проверяет длину в байтах, допустимость UTF-8 и наличие видимого символа.
bool validText(const string& s, size_t limit) {
    if (s.empty() || s.size() > limit)
        return false;
    bool visible = false;
    for (size_t i = 0; i < s.size();) {
        unsigned c = (unsigned char)s[i++], n = 0, min = 0;
        if (c >= 128) {
            if (c >= 194 && c <= 223) {
                n = 1;
                min = 128;
                c &= 31;
            } else if (c >= 224 && c <= 239) {
                n = 2;
                min = 2048;
                c &= 15;
            } else if (c >= 240 && c <= 244) {
                n = 3;
                min = 65536;
                c &= 7;
            } else
                return false;
            while (n--) {
                if (i == s.size())
                    return false;
                unsigned b = (unsigned char)s[i++];
                if ((b & 192) != 128)
                    return false;
                c = (c << 6) | (b & 63);
            }
            if (c < min || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff))
                return false;
        }
        if (c < 32 || (c >= 127 && c <= 159))
            return false;
        if (!(c == 32 || c == 160 || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 ||
              c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000))
            visible = true;
    }
    return visible;
}

// Запрашивает и проверяет текстовое поле указанной длины.
string field(const string& label, size_t max) {
    string rule = label + " (1–" + to_string(max) + " байт UTF-8, возможна отмена)";
    auto s = prompt(rule);
    if (!validText(s, max))
        throw Error("Неверное поле: " + rule);
    return s;
}

// Проверяет положительное целое, полностью разбирая строку.
uint32_t number(const string& label) {
    auto s = prompt(label + " (целое 1–4294967295, возможна отмена)");
    uint32_t n = 0;
    auto r = from_chars(s.data(), s.data() + s.size(), n);
    if (r.ec != errc{} || r.ptr != s.data() + s.size() || !n)
        throw Error(label + ": требуется положительное целое до 4294967295");
    return n;
}

// Проверяет выбор одного из двух предложенных значений.
string choose(const string& label, const string& a, const string& b, bool cancellable) {
    auto s = prompt(label + " (" + a + " / " + b + ")", false, cancellable);
    if (s != a && s != b)
        throw Error("Допустимые значения: " + a + " / " + b + ". Операция отменена");
    return s;
}

// Запрашивает подтверждение операции или прерывает её.
void confirm(const string& action) {
    if (choose(action, "Да", "Нет") == "Нет")
        throw Error("Операция отменена");
}
} // namespace rental
