// cache <0x93800000 to 0x94000000, then the word at 0x807E3850> <code.bin> <map.bin> <dis.txt> [n] [KB of the second cache] [from to]: the places and memory the game's
// code touched (a program made with LIFT_TRACE, see tools/lift/lift.cpp) through a model of the PS3 processor's caches:
// 32 KB for code (2 ways), 32 KB for data (4 ways, stores go through), 512 KB for both (8 ways), lines of 128 bytes.
// clang++ -O2 -std=c++17 -o out/cache tools/cache.cpp
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>
using namespace std; using u32 = uint32_t;
static vector<uint8_t> file(const char* n) { vector<uint8_t> v; FILE* f = fopen(n, "rb"); if (!f) { perror(n); exit(1); } fseek(f, 0, SEEK_END); v.resize(ftell(f)); rewind(f); if (fread(v.data(), 1, v.size(), f) != v.size()) exit(1); fclose(f); return v; }
static u32 be(const uint8_t* p) { return u32(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
struct Cache { u32 sets, ways; vector<u32> tag; vector<uint64_t> at; uint64_t now = 0;
    Cache(u32 size, u32 w) : sets(size / 128 / w), ways(w), tag(sets * w, ~0u), at(sets * w) {}
    bool touch(u32 line, bool make = true) { u32 s = line % sets * ways, old = s; now++; for (u32 i = s; i < s + ways; i++) { if (tag[i] == line) { at[i] = now; return true; } if (at[i] < at[old]) old = i; } if (make) { tag[old] = line; at[old] = now; } return false; } };
int main(int c, char** v) {
    if (c < 5) return 1;
    auto mem = file(v[1]), map_ = file(v[3]); const size_t N = c > 5 ? atoi(v[5]) : 40, L2 = c > 6 ? atoi(v[6]) : 512; const u32 from = c > 8 ? strtoul(v[7], 0, 16) : 0, to = c > 8 ? strtoul(v[8], 0, 16) : 0;
    const uint8_t* ring = mem.data(); const size_t R = 0x800000 / 4;
    vector<u32> at, host; vector<char> lead; for (size_t i = 0; i < map_.size(); i += 8) { at.push_back(be(&map_[i])); u32 h = be(&map_[i + 4]); host.push_back(h & ~1u); lead.push_back(h & 1); }
    unordered_map<u32, u32> where; for (u32 i = 0; i < at.size(); i++) where[at[i]] = i;
    // the game's instructions that touch memory, as lift.cpp has them; and where functions begin
    struct Mem { u32 k; uint8_t store, pre; }; vector<vector<Mem>> mems(at.size()); vector<string> text(at.size()); vector<u32> starts;
    { vector<Mem> of(at.size(), Mem{~0u, 0, 0}); char l[300]; FILE* f = fopen(v[4], "r"); while (fgets(l, sizeof l, f)) { if (strlen(l) < 12 || l[8] != ':') continue; u32 a = strtoul(string(l, 8).c_str(), 0, 16); auto w = where.find(a); if (w == where.end()) continue; string s(l + 10); while (!s.empty() && s.back() <= ' ') s.pop_back(); text[w->second] = s;
          string op = s.substr(0, s.find(' ')); if (op == "bl") starts.push_back(strtoul(s.c_str() + s.find("0x"), 0, 16));
          const bool ld = (op[0] == 'l' && op != "li" && op != "lis") || op.rfind("psq_l", 0) == 0, st = (op.rfind("st", 0) == 0 && op != "sth_") || op.rfind("psq_st", 0) == 0, pre = op.rfind("dcb", 0) == 0; if (!(ld || st || pre) || op == "dcbi" || op == "dcbst" || op == "dcbf") continue;
          if (s.find("(r1)") != string::npos || s.find("(r2)") != string::npos || s.find("(r13)") != string::npos) continue;
          of[w->second] = {w->second, uint8_t(st || op == "dcbz"), uint8_t(op.rfind("dcbt", 0) == 0)}; } fclose(f);
      u32 b = 0; for (u32 i = 0; i < at.size(); i++) { if (lead[i] || (i && at[i] != at[i - 1] + 4)) b = i; if (of[i].k != ~0u) mems[b].push_back(of[i]); } }
    sort(starts.begin(), starts.end()); starts.erase(unique(starts.begin(), starts.end()), starts.end());
    const size_t p0 = 0, used = (be(&mem[0x800000]) & 0x7FFFFF) / 4;  // from the beginning of a picture on
    Cache i1(32 << 10, 2), d1(32 << 10, 4), l2(u32(L2) << 10, 8);
    struct Sum { double ins = 0, i1 = 0, i2 = 0, d1 = 0, d2 = 0, s2 = 0, n = 0; } all; map<u32, Sum> fn; map<u32, Sum> pc; size_t pictures = 0, lost = 0, blocks = 0; bool warm = false; u32 last = ~0u;
    double clock = 0, held = 0, heldCode = 0; unordered_map<u32, double> ready; size_t asked = 0, askedNew = 0, late = 0; const bool ahead = !getenv("NOAHEAD");
    // DUMP=<file>: everything that happens, for tools/ahead.cpp: kind (0 load, 1 store, 2 asked for, 3 code), place, address, tenths of a cycle of work before it
    FILE* dump = getenv("DUMP") ? fopen(getenv("DUMP"), "wb") : nullptr; double work = 0; auto say = [&](u32 kind, u32 pc, u32 a) { if (dump) { const u32 e[4] = {kind, pc, a, u32(work * 10)}; fwrite(e, 16, 1, dump); work = 0; } };
    auto ask = [&](u32 w) { say(2, 0, w ^ 0xC0000000u); if (!ahead) return; const u32 line = (w ^ 0xC0000000u) >> 7; asked++; if (d1.touch(line)) return; const bool two = l2.touch(line); ready[line] = clock + (two ? 40 : 450); askedNew += !two; };
    size_t half = 0; auto word = [&](size_t q) { return be(ring + 4 * ((p0 + q) % R)); };
    struct Call { u32 back, by; }; u32 loop = 0, base = 0, entry = 0; bool first = false; const u32 LOOP = getenv("LOOP") ? strtoul(getenv("LOOP"), 0, 16) : 0, FIRST = getenv("FIRST") ? strtoul(getenv("FIRST"), 0, 16) : 0; map<int, int> near; int turns = 0, nearn = 0, farn = 0; map<int, int> perturn; int inturn = 0; vector<Call> stack; map<pair<u32, vector<u32>>, double> who; const size_t deep = getenv("DEEP") ? atoi(getenv("DEEP")) : 0;
    for (size_t q = 0; q < used;) {
        u32 w = word(q++); if (w >> 30 == 1) { ask(w); continue; } if (w >= 0x80000000u) { lost++; continue; }
        auto f = where.find(w | 0x80000000u); if (f == where.end()) { lost++; continue; }
        const u32 k = f->second; const u32 A = at[k];
        if (A == 0x804BE06Cu && last != k) { pictures++; if (pictures == 1) { warm = true; all = Sum(); fn.clear(); pc.clear(); } }
        last = k; blocks++; if (LOOP && A == LOOP) { if (loop) perturn[inturn]++; inturn = 0; loop = 1; first = true; base = 0; turns++; }
        for (size_t d = 0; d < 16 && d < stack.size(); d++) if (stack[stack.size() - 1 - d].back == A) { stack.resize(stack.size() - 1 - d); break; }
        u32 e = k + 1; while (e < at.size() && !lead[e] && at[e] == at[e - 1] + 4) e++;
        // what follows belongs to this block until the next one begins
        size_t n = 0; u32 lastk = k; const auto& M = mems[k]; auto fs = upper_bound(starts.begin(), starts.end(), A); const u32 F = fs == starts.begin() ? A : fs[-1]; Sum& S = fn[F];
        while (q < used && n < M.size() && (word(q) >> 30 == 1 || word(q) >= 0x80000000u)) {
            if (word(q) >> 30 == 1) { ask(word(q++)); continue; }
            const u32 a = word(q++); const Mem& m = M[n++]; lastk = m.k; if (a >= 0xC0000000u) continue;
            say(m.store, at[m.k], a);
            const u32 line = a >> 7; if (first && at[m.k] == FIRST) { base = a; first = false; } Sum& P = pc[at[m.k]]; P.n++;
            if (m.store) { d1.touch(line, false); if (!l2.touch(line)) { S.s2++; P.s2++; all.s2++; } }
            else if (d1.touch(line)) { auto r = ready.find(line); if (r != ready.end()) { if (r->second > clock) { held += r->second - clock; late++; clock = r->second; } ready.erase(r); } } else { S.d1++; P.d1++; all.d1++; const auto row = l2.tag.begin() + line % l2.sets * 8; const double wait = find(row, row + 8, line) != row + 8 ? 40 : 450; clock += wait; held += wait; if (!l2.touch(line)) { S.d2++; P.d2++; all.d2++; if (loop && base) { inturn++; int o = int(a >> 7) - int(base >> 7); if (o >= -8 && o < 40) near[o]++, nearn++; else farn++; } if (deep) { vector<u32> s; for (size_t d = 0; d < deep && d < stack.size(); d++) s.push_back(stack[stack.size() - 1 - d].by); who[{at[m.k], s}]++; } } }
        }
        { const string& x = text[e - 1]; if (x.rfind("bl ", 0) == 0 || x.rfind("bctrl", 0) == 0) { if (stack.size() > 200) stack.erase(stack.begin(), stack.begin() + 100); stack.push_back({at[e - 1] + 4, at[e - 1]}); } }
        const u32 stop = n < M.size() ? (n ? lastk + 1 : k + 1) : e; S.ins += stop - k; S.n++; all.ins += stop - k; clock += 2.2 * (stop - k); work += 2.2 * (stop - k);
        const u32 h0 = host[k], h1 = max(host[stop - 1] + 4, h0 + 4); for (u32 l = h0 >> 7; l <= (h1 - 4) >> 7; l++) { say(3, A, l | 0x01000000u); if (!i1.touch(l | 0x01000000u)) { S.i1++; all.i1++; clock += 40; heldCode += 40; if (!l2.touch(l | 0x01000000u)) { S.i2++; all.i2++; clock += 410; heldCode += 410; } } }
    }
    if (dump) fclose(dump);
    const double pics = max<size_t>(pictures, 1) - (pictures > 0 ? 0.0 : 0.0);
    auto cost = [&](const Sum& s) { return (s.i1 + s.d1) * 40 + (s.i2 + s.d2) * 450; };
    printf("%zu blocks, %zu entries astray, %zu pictures begin; totals for what was seen (about %.2f pictures)\n", blocks, lost, pictures, pics);
    printf("%.0f instructions of the game; code: %.0f lines not in the first cache, %.0f of them from memory; data: %.0f and %.0f; stores to lines not there: %.0f; about %.2f ms of waiting\n", all.ins, all.i1, all.i2, all.d1, all.d2, all.s2, cost(all) / 3.2e6);
    if (LOOP) { printf("%d turns; misses near the object %d, elsewhere %d\nlines from it:", turns, nearn, farn); for (auto& e : near) printf(" %d:%d", e.first, e.second); printf("\nmisses in a turn:"); for (auto& e : perturn) printf(" %d:%d", e.first, e.second); puts(""); return 0; }
    if (deep) { vector<pair<double, const pair<const pair<u32, vector<u32>>, double>*>> o; for (auto& e : who) o.push_back({e.second, &e}); sort(o.rbegin(), o.rend()); for (size_t i = 0; i < N && i < o.size(); i++) { printf("%5.0f  %08X %-26s", o[i].first, o[i].second->first.first, text[where[o[i].second->first.first]].c_str()); for (u32 b : o[i].second->first.second) printf(" < %08X", b); puts(""); } return 0; }
    printf("held up: %.2f ms for data, %.2f ms for code; asked ahead %zu times, %zu of them from memory, %zu not there in time\n", held / 3.2e6, heldCode / 3.2e6, asked, askedNew, late);
    if (from) { for (auto& e : pc) if (e.first >= from && e.first < to) printf("%08X %-34s %7.0f times, %6.0f from the second, %6.0f from memory, %5.0f stores\n", e.first, text[where[e.first]].c_str(), e.second.n, e.second.d1 - e.second.d2, e.second.d2, e.second.s2); return 0; }
    vector<pair<double, u32>> o; for (auto& e : fn) o.push_back({cost(e.second), e.first}); sort(o.rbegin(), o.rend()); double sofar = 0;
    for (size_t i = 0; i < N && i < o.size(); i++) { const Sum& s = fn[o[i].second]; sofar += o[i].first; printf("%08X %9.0f cycles %5.1f%% %5.1f%%  %8.0f instr  code %5.0f %5.0f  data %5.0f %5.0f\n", o[i].second, o[i].first, 100 * o[i].first / cost(all), 100 * sofar / cost(all), s.ins, s.i1, s.i2, s.d1, s.d2); }
    vector<pair<double, u32>> z; for (auto& e : pc) z.push_back({(e.second.d1) * 40 + e.second.d2 * 450, e.first}); sort(z.rbegin(), z.rend()); puts("\nsingle loads");
    for (size_t i = 0; i < N && i < z.size(); i++) { const Sum& s = pc[z[i].second]; auto fs = upper_bound(starts.begin(), starts.end(), z[i].second); printf("%08X in %08X %-30s %6.0f times %6.0f second %6.0f memory\n", z[i].second, fs[-1], text[where[z[i].second]].c_str(), s.n, s.d1 - s.d2, s.d2); }
}
