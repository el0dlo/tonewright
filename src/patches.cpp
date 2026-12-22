#include "patches.h"
#include <cctype>
#include <sstream>

const std::vector<PatchDef>& patches() {
    static const std::vector<PatchDef> p{
        // ---- Keyboards
        {"Keyboards", "Grand Piano", "piano", {}, {{"reverb", {{"mix", 0.15f}, {"size", 0.55f}}}}},
        {"Keyboards", "Bright Piano", "piano", {{"bright", 0.88f}, {"hammer", 0.65f}}, {{"reverb", {{"mix", 0.14f}}}}},
        {"Keyboards", "Felt Piano", "piano", {{"bright", 0.18f}, {"hammer", 0.1f}, {"decay", 0.4f}},
         {{"reverb", {{"mix", 0.3f}, {"size", 0.72f}}}}},
        {"Keyboards", "Vintage Electric Piano", "epiano", {}, {{"chorus", {{"mix", 0.3f}}}, {"reverb", {{"mix", 0.15f}}}}},
        {"Keyboards", "Bell Keys", "epiano", {{"bell", 0.95f}, {"bark", 0.22f}, {"decay", 4.5f}, {"tdepth", 0}},
         {{"reverb", {{"mix", 0.3f}, {"size", 0.7f}}}}},
        {"Keyboards", "Jazz Organ", "organ", {}, {{"reverb", {{"mix", 0.12f}}}}},
        {"Keyboards", "Rock Organ", "organ",
         {{"d16", 8}, {"d513", 8}, {"d8", 8}, {"d4", 6}, {"d223", 4}, {"d2", 5}, {"drive", 0.7f}, {"rotary", 2}, {"perc", 0}},
         {{"reverb", {{"mix", 0.12f}}}}},
        {"Keyboards", "Cathedral Organ", "organ",
         {{"d16", 8}, {"d513", 0}, {"d8", 8}, {"d4", 7}, {"d223", 3}, {"d2", 6}, {"perc", 0}, {"click", 0}, {"rotary", 0}, {"drive", 0}},
         {{"reverb", {{"mix", 0.45f}, {"size", 0.93f}, {"damp", 0.25f}}}}},
        // ---- Synths
        {"Synths", "Classic Saw Lead", "synth",
         {{"det", 12}, {"cut", 3500}, {"res", 0.3f}, {"env", 0.4f}, {"fd", 0.3f}, {"fs", 0.5f}, {"r", 0.2f}, {"vib", 0.15f}},
         {{"delay", {{"mix", 0.2f}}}, {"reverb", {{"mix", 0.12f}}}}},
        {"Synths", "Square Lead", "synth",
         {{"w1", 1}, {"w2", 1}, {"semi", 12}, {"mix", 0.3f}, {"cut", 5000}, {"env", 0.2f}, {"vib", 0.1f}},
         {{"delay", {{"mix", 0.22f}, {"time", 1}}}}},
        {"Synths", "Warm Pad", "synth",
         {{"det", 14}, {"uni", 3}, {"spread", 0.8f}, {"cut", 900}, {"env", 0.25f}, {"fa", 1.2f}, {"fd", 2}, {"fs", 0.7f},
          {"a", 0.7f}, {"d", 1}, {"s", 0.9f}, {"r", 1.8f}},
         {{"chorus", {{"mix", 0.4f}}}, {"reverb", {{"mix", 0.35f}, {"size", 0.8f}}}}},
        {"Synths", "Glass Pad", "synth",
         {{"w1", 2}, {"w2", 3}, {"semi", 12}, {"uni", 3}, {"cut", 6000}, {"a", 0.4f}, {"r", 2.2f}, {"s", 0.9f}},
         {{"chorus", {{"mix", 0.4f}}}, {"reverb", {{"mix", 0.4f}, {"size", 0.85f}}}}},
        {"Synths", "Super Saw", "synth",
         {{"uni", 5}, {"det", 22}, {"spread", 1}, {"cut", 7000}, {"env", 0.2f}, {"a", 0.01f}, {"r", 0.35f}},
         {{"reverb", {{"mix", 0.2f}}}}},
        {"Synths", "Pluck Synth", "synth",
         {{"w2", 1}, {"mix", 0.4f}, {"cut", 500}, {"env", 0.65f}, {"fd", 0.18f}, {"fs", 0}, {"d", 0.3f}, {"s", 0}, {"r", 0.25f}, {"res", 0.3f}},
         {{"delay", {{"mix", 0.25f}}}, {"reverb", {{"mix", 0.15f}}}}},
        {"Synths", "Brass Stack", "synth",
         {{"det", 6}, {"uni", 3}, {"cut", 700}, {"env", 0.5f}, {"fa", 0.06f}, {"fd", 0.5f}, {"fs", 0.6f}, {"a", 0.04f}, {"s", 0.9f}, {"r", 0.2f}},
         {{"reverb", {{"mix", 0.15f}}}}},
        {"Synths", "Acid Line", "synth",
         {{"mix", 0}, {"cut", 300}, {"res", 0.85f}, {"env", 0.6f}, {"fd", 0.15f}, {"fs", 0.1f}, {"s", 0.7f}, {"r", 0.08f}, {"key", 0.3f}},
         {{"drive", {{"gain", 0.4f}, {"cab", 0}}}, {"delay", {{"mix", 0.15f}, {"time", 0}}}}},
        // ---- Strings
        {"Strings", "String Ensemble", "synth",
         {{"det", 18}, {"uni", 5}, {"spread", 0.9f}, {"cut", 2600}, {"env", 0.1f}, {"a", 0.25f}, {"s", 1}, {"r", 0.6f}, {"vib", 0.12f}, {"lrate", 5.5f}},
         {{"chorus", {{"mix", 0.3f}}}, {"reverb", {{"mix", 0.35f}, {"size", 0.8f}}}}},
        {"Strings", "Slow Strings", "synth",
         {{"det", 16}, {"uni", 5}, {"spread", 0.9f}, {"cut", 1800}, {"env", 0.1f}, {"a", 0.9f}, {"s", 1}, {"r", 1.4f}, {"vib", 0.1f}},
         {{"reverb", {{"mix", 0.4f}, {"size", 0.85f}}}}},
        {"Strings", "Pizzicato Strings", "pluck",
         {{"bright", 0.3f}, {"damp", 0.7f}, {"sustain", 0.5f}, {"pick", 0.35f}, {"body", 0.8f}},
         {{"reverb", {{"mix", 0.35f}, {"size", 0.75f}}}}},
        {"Strings", "Harp", "pluck",
         {{"bright", 0.5f}, {"damp", 0.2f}, {"sustain", 8}, {"pick", 0.4f}, {"body", 0.3f}, {"rel", 1.5f}},
         {{"reverb", {{"mix", 0.35f}, {"size", 0.8f}}}}},
        // ---- Bass
        {"Bass", "Sub Bass", "synth",
         {{"w1", 3}, {"w2", 3}, {"sub", 0.6f}, {"cut", 500}, {"env", 0.1f}, {"s", 1}, {"r", 0.12f}, {"key", 0}}, {}},
        {"Bass", "Deep Synth Bass", "synth",
         {{"w2", 1}, {"semi", -12}, {"sub", 0.5f}, {"cut", 350}, {"env", 0.5f}, {"fd", 0.22f}, {"fs", 0.2f}, {"res", 0.35f}, {"r", 0.1f}},
         {{"comp", {}}}},
        {"Bass", "Finger Bass", "pluck",
         {{"bright", 0.25f}, {"damp", 0.6f}, {"sustain", 3}, {"pick", 0.3f}, {"body", 0.5f}}, {{"comp", {}}}},
        {"Bass", "Picked Bass", "pluck",
         {{"bright", 0.7f}, {"damp", 0.4f}, {"sustain", 3.5f}, {"pick", 0.1f}, {"body", 0.3f}}, {{"comp", {}}}},
        // ---- Guitars
        {"Guitars", "Nylon Guitar", "pluck",
         {{"bright", 0.35f}, {"damp", 0.5f}, {"sustain", 3}, {"pick", 0.25f}, {"body", 0.7f}}, {{"reverb", {{"mix", 0.18f}}}}},
        {"Guitars", "Steel Acoustic", "pluck",
         {{"bright", 0.8f}, {"damp", 0.25f}, {"sustain", 6}, {"pick", 0.14f}, {"body", 0.6f}}, {{"reverb", {{"mix", 0.18f}}}}},
        {"Guitars", "Clean Electric", "pluck",
         {{"bright", 0.6f}, {"damp", 0.3f}, {"sustain", 7}, {"pick", 0.2f}, {"body", 0.1f}},
         {{"chorus", {{"mix", 0.35f}}}, {"reverb", {{"mix", 0.2f}}}}},
        {"Guitars", "Overdriven Guitar", "pluck",
         {{"bright", 0.7f}, {"damp", 0.3f}, {"sustain", 9}, {"body", 0}},
         {{"drive", {{"gain", 0.65f}}}, {"reverb", {{"mix", 0.15f}}}}},
        // ---- Drums
        {"Drums", "Studio Kit", "drums", {}, {{"comp", {{"thr", -14}, {"ratio", 3}}}, {"reverb", {{"mix", 0.08f}, {"size", 0.4f}}}}},
        {"Drums", "808 Kit", "drums",
         {{"ktune", 44}, {"kdecay", 0.85f}, {"kpunch", 0.25f}, {"stune", 175}, {"ssnap", 0.8f}, {"sdecay", 0.3f}, {"hdecay", 0.2f},
          {"htone", 0.7f}, {"drive", 0.1f}}, {}},
        {"Drums", "Electro Kit", "drums",
         {{"ktune", 58}, {"kdecay", 0.2f}, {"kpunch", 0.9f}, {"stune", 220}, {"ssnap", 0.9f}, {"sdecay", 0.15f}, {"hdecay", 0.1f},
          {"htone", 0.9f}, {"drive", 0.4f}}, {{"comp", {}}}},
        {"Drums", "Lo-Fi Kit", "drums",
         {{"ktune", 50}, {"kdecay", 0.4f}, {"kpunch", 0.4f}, {"ssnap", 0.45f}, {"htone", 0.2f}, {"drive", 0.3f}},
         {{"crush", {{"bits", 10}, {"down", 4}, {"mix", 0.6f}}}, {"eq", {{"high", -8}, {"low", 3}}}}},
        // ---- Sampler (plays your own audio files)
        {"Sampler", "Sampler", "sampler", {}, {{"reverb", {{"mix", 0.12f}}}}},
        {"Sampler", "Looping Sampler", "sampler", {{"loop", 1}, {"att", 0.05f}, {"rel", 0.6f}}, {{"reverb", {{"mix", 0.25f}}}}},
    };
    return p;
}

const PatchDef* findPatch(const std::string& name) {
    for (const PatchDef& p : patches()) if (p.name == name) return &p;
    return nullptr;
}

void applyPatch(Track& t, const PatchDef& p, int sr) {
    t.inst = makeInstrument(p.inst);
    for (auto& kv : p.params) t.inst->set(kv.first, kv.second);
    t.inst->prepare(sr);
    t.fx.clear();
    for (const FxDef& f : p.fx) {
        auto e = makeEffect(f.type);
        if (!e) continue;
        for (auto& kv : f.params) e->set(kv.first, kv.second);
        e->prepare(sr);
        t.fx.push_back(std::move(e));
    }
    t.patch = p.name;
    t.active.clear();
}

// ---------------------------------------------------------------------------------------
// Loop library, written as small pattern strings (16 steps per bar)
// ---------------------------------------------------------------------------------------
namespace {

int noteNum(const std::string& s) {  // "C4" = 60, "Eb2", "F#3"
    static const int base[7] = {9, 11, 0, 2, 4, 5, 7};  // A B C D E F G
    if (s.empty() || s[0] < 'A' || s[0] > 'G') return -1;
    int n = base[s[0] - 'A'];
    size_t i = 1;
    if (i < s.size() && s[i] == '#') { n++; i++; }
    else if (i < s.size() && s[i] == 'b') { n--; i++; }
    return n + 12 * (std::atoi(s.c_str() + i) + 1);
}

// Tokens are 16th steps: "." rest, "-" hold, otherwise note names joined by "+".
std::vector<Note> line(const std::string& pat, float vel = 0.8f, double gate = 0.92) {
    std::vector<Note> out;
    std::istringstream ss(pat);
    std::string tok;
    int step = 0;
    size_t groupStart = 0;
    while (ss >> tok) {
        if (tok == "-") { for (size_t i = groupStart; i < out.size(); i++) out[i].len += 0.25; }
        else if (tok != ".") {
            groupStart = out.size();
            std::istringstream ts(tok);
            std::string nm;
            while (std::getline(ts, nm, '+')) {
                int p = noteNum(nm);
                if (p >= 0) out.push_back({step * 0.25, 0.25, p, step % 4 == 0 ? vel : vel * 0.86f});
            }
        } else groupStart = out.size();
        step++;
    }
    for (Note& n : out) n.len *= gate;
    return out;
}

// One row per drum: 'x' hit, 'X' accent, 'o' ghost.
std::vector<Note> drums(std::initializer_list<std::pair<int, const char*>> rows) {
    std::vector<Note> out;
    for (auto& r : rows) {
        int step = 0;
        for (const char* c = r.second; *c; c++) {
            if (*c == ' ') continue;
            if (*c == 'x' || *c == 'X' || *c == 'o')
                out.push_back({step * 0.25, 0.2, r.first, *c == 'X' ? 1.f : (*c == 'x' ? 0.82f : 0.45f)});
            step++;
        }
    }
    return out;
}

typedef std::vector<int> Chord;
const Chord Cm7{48, 51, 55, 58}, Ab{44, 48, 51, 55}, Eb{51, 55, 58, 62}, Bb{46, 50, 53, 57};
const std::vector<Chord> kProg{Cm7, Ab, Eb, Bb};
const Chord CM{48, 52, 55, 60}, GM{43, 47, 50, 55}, Am{45, 48, 52, 57}, FM{41, 45, 48, 53}, Fm{41, 44, 48, 53}, Gm{43, 46, 50, 55};
const std::vector<Chord> kMajor{CM, GM, Am, FM};        // major-key pop progression
const std::vector<Chord> kDark{Cm7, Fm, Ab, Gm};        // darker minor progression

// Strike each bar's chord following a 16-step rhythm ('x' strike, '-' hold, '.' rest).
std::vector<Note> comp(const std::vector<Chord>& prog, const char* rhythm, int transpose = 0, float vel = 0.72f) {
    std::vector<Note> out;
    for (size_t b = 0; b < prog.size(); b++) {
        size_t groupStart = out.size();
        int step = 0;
        for (const char* c = rhythm; *c; c++) {
            if (*c == ' ') continue;
            if (*c == 'x') {
                groupStart = out.size();
                for (int p : prog[b]) out.push_back({b * 4 + step * 0.25, 0.25, p + transpose, vel});
            } else if (*c == '-') { for (size_t i = groupStart; i < out.size(); i++) out[i].len += 0.25; }
            else groupStart = out.size();
            step++;
        }
    }
    for (Note& n : out) n.len *= 0.95;
    return out;
}

// Arpeggiate each bar's chord; order holds chord-tone indices (+4 = octave up).
std::vector<Note> arp(const std::vector<Chord>& prog, const std::vector<int>& order, double stepLen, int transpose, float vel = 0.75f, double gate = 0.9) {
    std::vector<Note> out;
    int perBar = (int)(4.0 / stepLen);
    for (size_t b = 0; b < prog.size(); b++)
        for (int i = 0; i < perBar; i++) {
            int o = order[i % order.size()];
            if (o < 0) continue;
            int p = prog[b][o % 4] + 12 * (o / 4) + transpose;
            out.push_back({b * 4 + i * stepLen, stepLen * gate, p, i % 2 == 0 ? vel : vel * 0.82f});
        }
    return out;
}

}  // namespace

const std::vector<LoopDef>& loops() {
    static const std::vector<LoopDef> l{
        {"Drums", "Pocket Groove", "Studio Kit", 2,
         drums({{36, "x..o..x. ..x..o.. x..o..x. ..x....o"}, {38, "....x..o ....x... ....x..o ....x.o."},
                {42, "x.x.x.x. x.x.x.x. x.x.x.x. x.x.x..."}, {46, "........ ........ ........ ......x."}})},
        {"Drums", "Rock Steady", "Studio Kit", 2,
         drums({{36, "x.....x. x....... x.....x. x.x....."}, {38, "....X... ....X... ....X... ....X.xx"},
                {42, "x.x.x.x. x.x.x.x. x.x.x.x. x.x.x.x."}, {49, "X....... ........ ........ ........"}})},
        {"Drums", "Half-Time Shuffle", "Studio Kit", 2,
         drums({{36, "x.....o. ......x. x....... ..x....."}, {38, "........ X....... ........ X.....o."},
                {42, "x..xx..x x..xx..x x..xx..x x..xx..x"}, {51, "........ ........ ....x... ........"}})},
        {"Drums", "Breakbeat", "Studio Kit", 2,
         drums({{36, "x.x..... ..x..x.. x.x..... ..x....."}, {38, "....x..o .o..x... ....x..o .o..x.xx"},
                {42, "x.x.x.x. x.x.x.x. x.x.x.x. x.x.x.x."}, {46, ".......x ........ .......x ........"}})},
        {"Drums", "Four on the Floor", "Electro Kit", 1,
         drums({{36, "x...x...x...x..."}, {39, "....x.......x..."}, {42, "..x...x...x...x."}, {46, "..............x."}})},
        {"Drums", "Disco Hats", "Electro Kit", 1,
         drums({{36, "x...x...x...x..."}, {38, "....x.......x..."}, {42, "x.xxx.xxx.xxx.xx"}, {46, "..x...x...x...x."}})},
        {"Drums", "Boom Bap", "Lo-Fi Kit", 2,
         drums({{36, "x......x ..x..... x......x .xx....."}, {38, "....x... ....x... ....x... ....x..o"},
                {42, "x.x.x.x. x.x.x.x. x.x.x.x. x.x.x.x."}, {70, "..o...o. ..o...o. ..o...o. ..o...o."}})},
        {"Drums", "Trap Hats", "808 Kit", 2,
         drums({{36, "x.......  ..x..... x......x ..x....."}, {39, "........ x....... ........ x......."},
                {42, "x.x.x.x. x.x.xxxx x.x.x.x. x.xxx.xx"}, {46, "........ ........ ......x. ........"}})},
        {"Drums", "Percussion Bed", "Studio Kit", 1,
         drums({{70, "x.xxx.xxx.xxx.xx"}, {54, "....x.......x..."}, {56, "x..x..x...x.x..."}, {37, "..x.....x.x....."}})},

        {"Bass", "Root Walker", "Finger Bass", 4,
         line("C2 - . C2 . . G1 - C2 - . Eb2 - . G2 -  Ab1 - . Ab1 . . Eb2 - Ab1 - . C2 - . Eb2 - "
              "Eb2 - . Eb2 . . Bb1 - Eb2 - . G2 - . Bb2 -  Bb1 - . Bb1 . . F2 - Bb1 - . D2 - . F2 G2")},
        {"Bass", "Picked Eighths", "Picked Bass", 4,
         line("C2 . C2 . C2 . C2 . C2 . C2 . C2 . Eb2 .  Ab1 . Ab1 . Ab1 . Ab1 . Ab1 . Ab1 . Ab1 . G1 . "
              "Eb2 . Eb2 . Eb2 . Eb2 . Eb2 . Eb2 . Eb2 . D2 .  Bb1 . Bb1 . Bb1 . Bb1 . Bb1 . Bb1 . D2 . F2 .")},
        {"Bass", "Octave Pulse", "Deep Synth Bass", 4,
         line("C2 . C3 . C2 . C3 . C2 . C3 . C2 C3 . C3  Ab1 . Ab2 . Ab1 . Ab2 . Ab1 . Ab2 . Ab1 Ab2 . Ab2 "
              "Eb2 . Eb3 . Eb2 . Eb3 . Eb2 . Eb3 . Eb2 Eb3 . Eb3  Bb1 . Bb2 . Bb1 . Bb2 . Bb1 . Bb2 . Bb1 Bb2 . Bb2")},
        {"Bass", "Sub Drop", "Sub Bass", 4,
         line("C2 - - - - - . . C2 - - . . . C2 -  Ab1 - - - - - . . Ab1 - - . . . Ab1 - "
              "Eb2 - - - - - . . Eb2 - - . . . Eb2 -  Bb1 - - - - - . . Bb1 - - . D2 - F2 -", 0.9f)},
        {"Bass", "Acid Runner", "Acid Line", 2,
         line("C2 C2 C3 C2 . Eb2 C2 G2 C2 C3 . C2 Bb1 C2 Eb3 C2  C2 C2 C3 C2 . Eb2 C2 G2 Ab2 G2 . Eb2 C2 Bb1 G1 Bb1", 0.85f, 0.7)},

        {"Keys", "Seventh Comp", "Vintage Electric Piano", 4, comp(kProg, "x-..x-.. ..x-..x-", 12)},
        {"Keys", "Piano Ballad", "Grand Piano", 4, arp(kProg, {0, 2, 4, 5, 6, 5, 4, 2}, 0.5, 0, 0.7f, 1.6)},
        {"Keys", "Piano Chords", "Grand Piano", 4, comp(kProg, "x------- x---x---", 12, 0.75f)},
        {"Keys", "Organ Stabs", "Jazz Organ", 4, comp(kProg, "..x...x. .x..x-..", 12)},
        {"Keys", "Bell Motif", "Bell Keys", 4, arp(kProg, {4, -1, 6, 5, -1, 7, 6, -1}, 0.5, 12, 0.7f, 1.8)},

        {"Synths", "Pad Swell", "Warm Pad", 4, comp(kProg, "x---------------", 12, 0.7f)},
        {"Synths", "String Bed", "String Ensemble", 4, comp(kProg, "x---------------", 12, 0.65f)},
        {"Synths", "Pluck Arp", "Pluck Synth", 4, arp(kProg, {0, 1, 2, 3, 4, 3, 2, 1}, 0.25, 12, 0.78f, 0.8)},
        {"Synths", "Saw Hook", "Classic Saw Lead", 4,
         line("G4 - - . Eb4 - G4 - Bb4 - - - G4 - . .  Ab4 - - . Eb4 - C5 - Bb4 - - - Ab4 - . . "
              "G4 - - . Bb4 - D5 - Eb5 - - - D5 - Bb4 -  F4 - - . Bb4 - D5 - C5 - - - Bb4 - A4 -", 0.82f)},
        {"Synths", "Brass Hits", "Brass Stack", 4, comp(kProg, "x-...... ..x.x-..", 12, 0.85f)},

        {"Guitars", "Nylon Picking", "Nylon Guitar", 4, arp(kProg, {0, 2, 3, 2, 4, 2, 3, 2}, 0.5, 0, 0.75f, 1.8)},
        {"Guitars", "Clean Strum", "Clean Electric", 4, comp(kProg, "x-..x.x- ..x-x.x.", 12, 0.7f)},
        {"Guitars", "Drive Chug", "Overdriven Guitar", 4,
         line("C2+G2 . C2+G2 . C2+G2 . C2+G2 C2+G2 . C2+G2 . C2+G2 Eb2+Bb2 - . .  "
              "Ab1+Eb2 . Ab1+Eb2 . Ab1+Eb2 . Ab1+Eb2 Ab1+Eb2 . Ab1+Eb2 . Ab1+Eb2 G1+D2 - . . "
              "Eb2+Bb2 . Eb2+Bb2 . Eb2+Bb2 . Eb2+Bb2 Eb2+Bb2 . Eb2+Bb2 . Eb2+Bb2 D2+A2 - . .  "
              "Bb1+F2 . Bb1+F2 . Bb1+F2 . Bb1+F2 Bb1+F2 . Bb1+F2 . Bb1+F2 D2+A2 - F2+C3 -", 0.85f, 0.75)},
        {"Guitars", "Harp Glide", "Harp", 4, arp(kProg, {0, 1, 2, 3, 4, 5, 6, 7}, 0.5, 12, 0.7f, 3.0)},
        // ---- more drums
        {"Drums", "Reggaeton Bounce", "Electro Kit", 1,
         drums({{36, "x...x...x...x..."}, {38, "...x..x....x..x."}, {42, "x.x.x.x.x.x.x.x."}})},
        {"Drums", "House Shuffle", "Electro Kit", 2,
         drums({{36, "x...x...x...x... x...x...x...x.x."}, {39, "....x.......x... ....x.......x..."},
                {42, "..xo..xo..xo..xo ..xo..xo..xo..xo"}, {46, "..x...x...x...x. ..x...x...x...x."}})},
        {"Drums", "Funk Ghosts", "Studio Kit", 2,
         drums({{36, "x..x..x...x..x.. x..x..x....xx..."}, {38, "....X..o.o..X..o ....X..o.o..X.oo"},
                {42, "xxxxxxxxxxxxxxxx xxxxxxxxxxxxxx.."}, {46, "................ ..............x."}})},
        {"Drums", "Slow Jam", "Lo-Fi Kit", 2,
         drums({{36, "x.........x..... x......x..x....."}, {37, "........x....... ........x......."},
                {42, "x...x...x...x... x...x...x...x.x."}, {70, "..x...x...x...x. ..x...x...x...x."}})},
        {"Drums", "Hip-Hop Swing", "808 Kit", 2,
         drums({{36, "x.....x...x..... x..x..x........."}, {38, "....x.......x... ....x.......x..x"},
                {42, "x..xx..xx..xx..x x..xx..xx..xx..x"}})},
        {"Drums", "Jungle Roll", "Studio Kit", 2,
         drums({{36, "x.........x..... x.....x...x....."}, {38, "....x..x.x..x... ....x..x.x..x.xx"},
                {42, "x.x.x.x.x.x.x.x. x.x.x.x.x.x.x.x."}, {51, "x...x...x...x... x...x...x...x..."}})},
        {"Drums", "Tom Fill", "Studio Kit", 1,
         drums({{36, "x.......x......."}, {50, "x.x............."}, {48, "..x.x.x........."}, {45, "......x.x.x....."}, {43, "..........x.x..."},
                {41, "............x.xx"}, {49, "................"}})},
        {"Drums", "Clap Stack", "808 Kit", 1,
         drums({{36, "x..x..x.x..x..x."}, {39, "....x.......x.xx"}, {42, "x.xxx.xxx.xxx.xx"}, {56, "..x.......x....."}})},
        {"Drums", "Ballad Brushes", "Studio Kit", 2,
         drums({{36, "x.......x.x..... x.......x......."}, {37, "....x.......x... ....x.......x..."},
                {70, "x.xxx.xxx.xxx.xx x.xxx.xxx.xxx.xx"}, {51, "x...x...x...x... x...x...x...x..."}})},

        // ---- melodies (C minor unless marked major)
        {"Melodies", "Night Drive Lead", "Classic Saw Lead", 4,
         line("C5 - - - Bb4 - G4 - - - Eb4 - G4 - - -  Ab4 - - - G4 - Eb4 - - - C4 - Eb4 - - - "
              "G4 - - - Bb4 - D5 - - - Eb5 - D5 - Bb4 -  D5 - - - C5 - Bb4 - F4 - - - - - . .", 0.82f)},
        {"Melodies", "Music Box", "Bell Keys", 4,
         line("G5 . Eb5 . C5 . Eb5 . G5 . C6 . G5 . Eb5 .  Ab5 . Eb5 . C5 . Eb5 . Ab5 . C6 . Ab5 . Eb5 . "
              "Bb5 . G5 . Eb5 . G5 . Bb5 . Eb6 . Bb5 . G5 .  Bb5 . F5 . D5 . F5 . Bb5 . D6 . C6 . Bb5 .", 0.7f, 1.8)},
        {"Melodies", "Lo-Fi Keys Riff", "Vintage Electric Piano", 4,
         line("Eb4+G4+Bb4 - - . . D5 - C5 - - . . G4 - Bb4 -  Eb4+Ab4+C5 - - . . Eb5 - C5 - - . . Ab4 - G4 - "
              "G4+Bb4+D5 - - . . Eb5 - D5 - - . . Bb4 - G4 -  F4+Bb4+D5 - - . . F5 - D5 - - - C5 - Bb4 - . .", 0.72f)},
        {"Melodies", "Whistle Tune", "Square Lead", 4,
         line("G5 - . G5 Bb5 - G5 - Eb5 - - - . . . .  Ab5 - . Ab5 C6 - Ab5 - Eb5 - - - . . . . "
              "Bb5 - . Bb5 D6 - Bb5 - G5 - - - Eb5 - - -  F5 - G5 - Ab5 - Bb5 - C6 - - - - - . .", 0.75f)},
        {"Melodies", "Pizzicato Dance", "Pizzicato Strings", 4,
         line("C4 . G4 . Eb4 . G4 . C5 . G4 . Eb4 . G4 .  Ab3 . Eb4 . C4 . Eb4 . Ab4 . Eb4 . C4 . Eb4 . "
              "Eb4 . Bb4 . G4 . Bb4 . Eb5 . Bb4 . G4 . Bb4 .  Bb3 . F4 . D4 . F4 . Bb4 . F4 . D5 . Bb4 .", 0.8f, 0.9)},
        {"Melodies", "Brass Fanfare", "Brass Stack", 4,
         line("C4+G4 - - C4+G4 Eb4+Bb4 - - - . . G4+C5 - - - . .  Ab3+Eb4 - - Ab3+Eb4 C4+Ab4 - - - . . Eb4+C5 - - - . . "
              "Eb4+Bb4 - - Eb4+Bb4 G4+Eb5 - - - . . Bb4+G5 - - - . .  Bb3+F4 - - Bb3+F4 D4+Bb4 - - - F4+D5 - - - - - . .", 0.86f)},
        {"Melodies", "Glass Arpeggio", "Glass Pad", 4, arp(kDark, {0, 2, 4, 6, 5, 4, 2, 1}, 0.5, 12, 0.7f, 1.6)},
        {"Melodies", "Dark Pluck Line", "Pluck Synth", 4, arp(kDark, {0, 4, 2, 4, 1, 4, 2, 5}, 0.25, 12, 0.8f, 0.8)},
        {"Melodies", "Supersaw Anthem", "Super Saw", 4, comp(kDark, "x-x-..x- x-..x-x-", 12, 0.8f)},
        {"Melodies", "Harp Lullaby", "Harp", 4, arp(kDark, {0, 2, 4, 5, 6, 5, 4, 2}, 0.5, 12, 0.68f, 2.5)},
        {"Melodies", "Sunny Piano Hook (major)", "Bright Piano", 4,
         line("E5 - D5 C5 - - G4 - C5 - D5 - E5 - - -  D5 - C5 B4 - - G4 - B4 - C5 - D5 - - - "
              "C5 - B4 A4 - - E4 - A4 - B4 - C5 - - -  A4 - G4 F4 - - A4 - C5 - - - D5 - - -", 0.8f)},
        {"Melodies", "Happy Bells (major)", "Bell Keys", 4, arp(kMajor, {4, 6, 5, 7, 6, 5, 4, 2}, 0.5, 12, 0.7f, 1.6)},
        {"Melodies", "Campfire Lead (major)", "Steel Acoustic", 4,
         line("G4 - E4 - C5 - - - B4 - A4 - G4 - - -  B4 - G4 - D5 - - - C5 - B4 - A4 - - - "
              "A4 - C5 - E5 - - - D5 - C5 - A4 - - -  A4 - F4 - C5 - - - B4 - A4 - G4 - - -", 0.8f, 1.2)},

        // ---- major-key parts that fit together (C G Am F)
        {"Keys", "Sunny Chords (major)", "Grand Piano", 4, comp(kMajor, "x---x-x- ..x-x---", 12, 0.75f)},
        {"Keys", "Organ Lift (major)", "Rock Organ", 4, comp(kMajor, "x------- x-x-x---", 12)},
        {"Synths", "Uplift Pad (major)", "Warm Pad", 4, comp(kMajor, "x---------------", 12, 0.7f)},
        {"Synths", "Major Arp", "Pluck Synth", 4, arp(kMajor, {0, 1, 2, 3, 4, 3, 2, 1}, 0.25, 12, 0.78f, 0.8)},
        {"Guitars", "Major Strum", "Steel Acoustic", 4, comp(kMajor, "x-..x.x- ..x-x.x.", 12, 0.72f)},
        {"Guitars", "Major Picking", "Nylon Guitar", 4, arp(kMajor, {0, 2, 3, 2, 4, 2, 3, 2}, 0.5, 0, 0.75f, 1.8)},
        {"Bass", "Major Bass Walk", "Finger Bass", 4,
         line("C2 - . C2 . . G1 - C2 - . E2 - . G2 -  G1 - . G1 . . D2 - G1 - . B1 - . D2 - "
              "A1 - . A1 . . E2 - A1 - . C2 - . E2 -  F1 - . F1 . . C2 - F1 - . A1 - . C2 D2")},
        {"Bass", "Major Synth Pulse", "Deep Synth Bass", 4,
         line("C2 . C2 . C2 . C3 . C2 . C2 . C2 C3 . C2  G1 . G1 . G1 . G2 . G1 . G1 . G1 G2 . G1 "
              "A1 . A1 . A1 . A2 . A1 . A1 . A1 A2 . A1  F1 . F1 . F1 . F2 . F1 . F1 . F1 F2 . G1")},
        {"Bass", "Dark Sub Line", "Sub Bass", 4,
         line("C2 - - - . . C2 - - - . . Eb2 - - -  F1 - - - . . F1 - - - . . Ab1 - - - "
              "Ab1 - - - . . Ab1 - - - . . C2 - - -  G1 - - - . . G1 - - - . . Bb1 - D2 -", 0.9f)},
        {"Keys", "Dark Chords", "Felt Piano", 4, comp(kDark, "x-------x---x---", 12, 0.7f)},
        {"Synths", "Dark String Bed", "Slow Strings", 4, comp(kDark, "x---------------", 12, 0.65f)},
    };
    return l;
}

const LoopDef* findLoop(const std::string& name) {
    for (const LoopDef& l : loops()) if (l.name == name) return &l;
    return nullptr;
}

std::vector<Note> loopNotes(const LoopDef& l, int transpose) {
    std::vector<Note> out = l.notes;
    if (l.category == "Drums" || transpose == 0) return out;
    for (Note& n : out) n.pitch = std::min(127, std::max(0, n.pitch + transpose));
    return out;
}

void buildDemoSong(Engine& e) {
    Project& pr = e.proj;
    pr.tempo = 96;
    struct Part { const char* loop; double startBar, bars; float vol; float pan; };
    const Part parts[] = {
        {"Pocket Groove", 4, 12, 0.78f, 0},   {"Root Walker", 4, 12, 0.8f, 0},
        {"Seventh Comp", 0, 16, 0.7f, -0.25f}, {"Pad Swell", 0, 16, 0.6f, 0.2f},
        {"Saw Hook", 8, 8, 0.55f, 0.1f},      {"Nylon Picking", 0, 8, 0.6f, 0.35f},
    };
    int color = 0;
    for (const Part& pt : parts) {
        const LoopDef* l = findLoop(pt.loop);
        const PatchDef* pd = l ? findPatch(l->patch) : nullptr;
        if (!l || !pd) continue;
        auto t = std::make_unique<Track>();
        t->type = Track::Midi; t->name = pd->name; t->color = color++; t->vol = pt.vol; t->pan = pt.pan;
        applyPatch(*t, *pd, e.sr);
        Clip c;
        c.name = l->name; c.start = pt.startBar * 4; c.len = pt.bars * 4; c.contentLen = l->bars * 4; c.notes = l->notes;
        t->clips.push_back(std::move(c));
        pr.tracks.push_back(std::move(t));
    }
}
