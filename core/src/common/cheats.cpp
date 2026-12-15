#include "cheats.h"

#include <cctype>

namespace emu {

const uint32_t kGameSharkSeeds[4] = {0x09F4FBBD, 0x9681884A, 0x352027E9, 0xF3DEE5A7};
const uint32_t kActionReplaySeeds[4] = {0x7AA9648F, 0x7FAE6994, 0xC0EFAAD5, 0x42712C57};

namespace {

constexpr uint32_t kTeaDelta = 0x9E3779B9;

// Splits a cheat into lines, each upper-cased with spaces, tabs and other
// separators reduced to single spaces. Empty lines are dropped.
std::vector<std::string> codeLines(const std::string& code) {
    std::vector<std::string> lines;
    std::string cur;
    bool space = false;
    auto flush = [&] {
        while (!cur.empty() && cur.back() == ' ') cur.pop_back();
        if (!cur.empty()) lines.push_back(cur);
        cur.clear();
        space = false;
    };
    for (char ch : code) {
        if (ch == '\n' || ch == '\r' || ch == ';' || ch == ',') { flush(); continue; }
        if (ch == ' ' || ch == '\t') { space = !cur.empty(); continue; }
        if (space) { cur += ' '; space = false; }
        cur += char(std::toupper(static_cast<unsigned char>(ch)));
    }
    flush();
    return lines;
}

bool isHex(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
    return true;
}

uint32_t hexValue(const std::string& s) { return uint32_t(std::stoul(s, nullptr, 16)); }

// Splits "XXXXXXXX YYYY", "XXXXXXXX:YYYY" or "XXXXXXXXYYYY" into two hex parts
// (the first being 8 digits when there is no separator).
bool splitPair(const std::string& line, std::string& a, std::string& b) {
    size_t sep = line.find_first_of(" :");
    if (sep == std::string::npos) {
        if (line.size() <= 8) return false;
        a = line.substr(0, 8);
        b = line.substr(8);
    } else {
        a = line.substr(0, sep);
        b = line.substr(sep + 1);
        while (!b.empty() && b[0] == ' ') b.erase(0, 1);
    }
    return isHex(a) && isHex(b);
}

std::string lineError(const std::string& line, const std::string& what) { return "\"" + line + "\": " + what; }

int region(uint32_t addr) { return int((addr >> 24) & 0xF); }
bool ramAddress(uint32_t addr) { return region(addr) == 2 || region(addr) == 3; }

// ---------------------------------------------------------------- GBA formats

std::string addCodeBreaker(const std::string& line, uint32_t op, uint16_t v, CheatProgram& out) {
    const uint32_t addr = op & 0x0FFFFFFF;
    CheatOp c;
    c.addr = addr;
    c.value = v;
    c.width = 2;
    switch (op >> 28) {
        case 0x0: case 0x1: return {};  // master code: game id / hook, not needed here
        case 0x2: c.kind = CheatOp::Or; break;
        case 0x3: c.kind = CheatOp::Write; c.width = 1; c.value = v & 0xFF; break;
        case 0x6: c.kind = CheatOp::And; break;
        case 0x7: c.kind = CheatOp::IfEq; break;
        case 0x8: c.kind = CheatOp::Write; break;
        case 0x9: return lineError(line, "encrypted CodeBreaker codes aren't supported; use the unencrypted version");
        case 0xA: c.kind = CheatOp::IfNe; break;
        case 0xB: c.kind = CheatOp::IfUgt; break;
        case 0xC: c.kind = CheatOp::IfUlt; break;
        case 0xD:
            if (addr != 0x0000020) return lineError(line, "this CodeBreaker code type isn't supported");
            // Pressed keys are active-low in KEYINPUT; the code lists the pressed ones.
            c.kind = CheatOp::IfButtons;
            c.value = v & 0x3FF;
            break;
        case 0xE: c.kind = CheatOp::Add; c.value = uint32_t(int32_t(int16_t(v))); break;
        case 0xF: c.kind = CheatOp::IfAnd; break;
        default: return lineError(line, "this CodeBreaker code type isn't supported (slide codes)");
    }
    out.ops.push_back(c);
    return {};
}

std::string addGameShark(const std::string& line, uint32_t a, uint32_t b, CheatProgram& out) {
    if (a == 0xDEADFACE) return lineError(line, "codes that change the encryption key aren't supported");
    CheatOp c;
    c.addr = a & 0x0FFFFFFF;
    c.value = b;
    switch (a >> 28) {
        case 0x0: c.width = 1; break;
        case 0x1: c.width = 2; break;
        case 0x2: c.width = 4; break;
        case 0x6: {
            RomPatch p;
            p.addr = (a & 0xFFFFFF) << 1;
            p.value = uint16_t(b);
            p.width = 2;
            out.patches.push_back(p);
            return {};
        }
        case 0xD: {
            static const CheatOp::Kind kinds[4] = {CheatOp::IfEq, CheatOp::IfNe, CheatOp::IfLe, CheatOp::IfGe};
            if ((b >> 20) > 3) return lineError(line, "unknown GameShark condition");
            c.kind = kinds[b >> 20];
            c.width = 2;
            c.value = b & 0xFFFF;
            break;
        }
        case 0xF: return {};  // master code (hook)
        default: return lineError(line, "this GameShark code type isn't supported");
    }
    out.ops.push_back(c);
    return {};
}

uint32_t parAddr(uint32_t x) { return (x & 0xFFFFF) | ((x << 4) & 0x0F000000); }

std::string addActionReplay(const std::string& line, uint32_t a, uint32_t b, CheatProgram& out) {
    if (b == 0x001DC0DE) return {};  // game id
    if (a == 0xDEADFACE) return lineError(line, "codes that change the encryption key aren't supported");
    if (a == 0) {
        if (b == 0) return {};  // end of list
        return lineError(line, "this Action Replay code type isn't supported");
    }
    if ((a >> 24) == 0xC4) return {};  // master code (hook)
    const int width = 1 << ((a >> 25) & 3);
    if (a & 0x38000000) {
        static const CheatOp::Kind kinds[8] = {CheatOp::IfEq, CheatOp::IfEq, CheatOp::IfNe, CheatOp::IfLt,
                                               CheatOp::IfGt, CheatOp::IfUlt, CheatOp::IfUgt, CheatOp::IfAnd};
        if (width > 4) return lineError(line, "this Action Replay condition isn't supported");
        CheatOp c;
        c.kind = kinds[(a >> 27) & 7];
        c.width = uint8_t(width);
        c.addr = parAddr(a);
        c.value = b;
        switch (a & 0xC0000000) {
            case 0x00000000: c.skip = 1; break;
            case 0x40000000: c.skip = 2; break;
            default: return lineError(line, "Action Replay block conditions aren't supported");
        }
        out.ops.push_back(c);
        return {};
    }
    if ((a & 0x01000000) && (a & 0xFE000000) != 0xC6000000) return lineError(line, "unknown Action Replay code");
    CheatOp c;
    c.addr = parAddr(a);
    c.width = uint8_t(width);
    switch (a & 0xC0000000) {
        case 0x00000000:
            c.kind = CheatOp::Write;
            if (width < 4) {
                c.count = (b >> (width * 8)) + 1;
                c.stride = uint32_t(width);
                if (c.count > 0x10000) return lineError(line, "fill is too long");
            }
            break;
        case 0x80000000: c.kind = CheatOp::Add; break;
        case 0xC0000000:
            c.kind = CheatOp::Write;
            c.width = uint8_t(((a >> 24) & 1) + 1);
            c.addr = 0x04000000 | (a & 0xFFFFFF);
            break;
        default: return lineError(line, "Action Replay pointer codes aren't supported");
    }
    c.value = b & (c.width >= 4 ? 0xFFFFFFFFu : (1u << (c.width * 8)) - 1);
    out.ops.push_back(c);
    return {};
}

// How plausible a decrypted line is for each device, to tell the two apart.
int gameSharkScore(uint32_t a, uint32_t b) {
    if (a == 0xDEADFACE) return 2;
    switch (a >> 28) {
        case 0x0: case 0x1: case 0x2: return ramAddress(a & 0x0FFFFFFF) ? 3 : -1;
        case 0x6: return 1;
        case 0xD: return (b >> 20) <= 3 && ramAddress(a & 0x0FFFFFFF) ? 2 : -1;
        case 0xF: return region(a) == 8 ? 2 : 0;
        default: return -2;
    }
}

int actionReplayScore(uint32_t a, uint32_t b) {
    if (b == 0x001DC0DE) return 4;
    if (a == 0xDEADFACE) return 2;
    if (a == 0) return b == 0 ? 1 : 0;
    if ((a >> 24) == 0xC4) return 2;
    if ((a & 0x01000000) && (a & 0xFE000000) != 0xC6000000) return -3;
    if ((a & 0xC0000000) == 0xC0000000) return 0;
    return ramAddress(parAddr(a)) ? 3 : -1;
}

}  // namespace

void cheatTeaDecrypt(uint32_t& a, uint32_t& b, const uint32_t s[4]) {
    uint32_t sum = kTeaDelta * 32;
    for (int i = 0; i < 32; ++i) {
        b -= ((a << 4) + s[2]) ^ (a + sum) ^ ((a >> 5) + s[3]);
        a -= ((b << 4) + s[0]) ^ (b + sum) ^ ((b >> 5) + s[1]);
        sum -= kTeaDelta;
    }
}

void cheatTeaEncrypt(uint32_t& a, uint32_t& b, const uint32_t s[4]) {
    uint32_t sum = 0;
    for (int i = 0; i < 32; ++i) {
        sum += kTeaDelta;
        a += ((b << 4) + s[0]) ^ (b + sum) ^ ((b >> 5) + s[1]);
        b += ((a << 4) + s[2]) ^ (a + sum) ^ ((a >> 5) + s[3]);
    }
}

std::string parseGbaCheat(const std::string& code, CheatProgram& out) {
    out = {};
    std::vector<std::string> lines = codeLines(code);
    if (lines.empty()) return "The cheat has no code";
    enum class Fmt { Raw, CodeBreaker, Encrypted };
    struct Line { std::string text; Fmt fmt; uint32_t a, b; int digits; };
    std::vector<Line> parsed;
    int gsScore = 0, arScore = 0;
    for (const std::string& l : lines) {
        std::string x, y;
        if (!splitPair(l, x, y) || x.size() != 8)
            return lineError(l, "not a GBA code (expected 8 digits, a space, then 4 or 8 digits)");
        Line p{l, Fmt::Raw, hexValue(x), hexValue(y), int(y.size())};
        if (l.find(':') != std::string::npos) {
            if (y.size() != 2 && y.size() != 4 && y.size() != 8) return lineError(l, "the value must be 2, 4 or 8 digits");
        } else if (y.size() == 4) {
            p.fmt = Fmt::CodeBreaker;
        } else if (y.size() == 8) {
            p.fmt = Fmt::Encrypted;
            uint32_t a = p.a, b = p.b;
            cheatTeaDecrypt(a, b, kGameSharkSeeds);
            gsScore += gameSharkScore(a, b);
            a = p.a, b = p.b;
            cheatTeaDecrypt(a, b, kActionReplaySeeds);
            arScore += actionReplayScore(a, b);
        } else {
            return lineError(l, "the second part must be 4 digits (CodeBreaker) or 8 digits (GameShark / Action Replay)");
        }
        parsed.push_back(p);
    }
    const bool actionReplay = arScore > gsScore;
    for (const Line& p : parsed) {
        std::string err;
        switch (p.fmt) {
            case Fmt::Raw: {
                CheatOp c;
                c.addr = p.a;
                c.value = p.b;
                c.width = uint8_t(p.digits / 2);
                out.ops.push_back(c);
                break;
            }
            case Fmt::CodeBreaker: err = addCodeBreaker(p.text, p.a, uint16_t(p.b), out); break;
            case Fmt::Encrypted: {
                uint32_t a = p.a, b = p.b;
                cheatTeaDecrypt(a, b, actionReplay ? kActionReplaySeeds : kGameSharkSeeds);
                err = actionReplay ? addActionReplay(p.text, a, b, out) : addGameShark(p.text, a, b, out);
                break;
            }
        }
        if (!err.empty()) { out = {}; return err; }
    }
    if (!out.ops.empty() && out.ops.back().kind >= CheatOp::IfEq) {
        out = {};
        return "The cheat ends with a condition but nothing after it";
    }
    return {};
}

// ---------------------------------------------------------------- Game Boy formats

std::string parseGbCheat(const std::string& code, CheatProgram& out) {
    out = {};
    std::vector<std::string> lines = codeLines(code);
    if (lines.empty()) return "The cheat has no code";
    for (std::string l : lines) {
        std::string compact;
        for (char c : l)
            if (c != ' ') compact += c;
        // Game Genie: ABC-DEF or ABC-DEF-GHI
        if ((compact.size() == 7 || compact.size() == 11) && compact[3] == '-' &&
            (compact.size() == 7 || compact[7] == '-')) {
            std::string g1 = compact.substr(0, 3), g2 = compact.substr(4, 3);
            std::string g3 = compact.size() == 11 ? compact.substr(8, 3) : "";
            if (!isHex(g1) || !isHex(g2) || (!g3.empty() && !isHex(g3)))
                return lineError(l, "a Game Genie code uses only 0-9 and A-F");
            uint32_t a = hexValue(g1), b = hexValue(g2);
            RomPatch p;
            p.value = uint16_t(a >> 4);
            p.addr = ((a & 0xF) << 8) | ((b >> 4) & 0xFF) | (((b & 0xF) ^ 0xF) << 12);
            if (p.addr >= 0x8000) return lineError(l, "this Game Genie code doesn't point into the cartridge");
            if (!g3.empty()) {
                uint32_t c = hexValue(g3);
                uint32_t v = ((c & 0xF00) << 20) | (c & 0xF);
                v = (v >> 2) | (v << 30);
                v |= v >> 24;
                p.check = true;
                p.compare = uint8_t((v ^ 0xBA) & 0xFF);
            }
            out.patches.push_back(p);
            continue;
        }
        // Raw: AAAA:VV
        if (compact.size() == 7 && compact[4] == ':' && isHex(compact.substr(0, 4)) && isHex(compact.substr(5))) {
            CheatOp c;
            c.addr = hexValue(compact.substr(0, 4));
            c.value = hexValue(compact.substr(5));
            out.ops.push_back(c);
            continue;
        }
        // GameShark: TTVVLLHH (type, value, address low, address high)
        if (compact.size() == 8 && isHex(compact)) {
            uint32_t op = hexValue(compact);
            CheatOp c;
            c.value = (op >> 16) & 0xFF;
            c.addr = ((op & 0xFF) << 8) | ((op >> 8) & 0xFF);
            if (c.addr < 0x8000) return lineError(l, "this GameShark code points into the cartridge ROM");
            out.ops.push_back(c);
            continue;
        }
        return lineError(l, "not a Game Boy code (GameShark: 8 digits like 010138CD; Game Genie: like 00A-17B-C49)");
    }
    return {};
}

}  // namespace emu
