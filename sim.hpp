#pragma once
// Approximate cube-only simulation at 240 ticks/s.
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace fw {
struct Box { double l, r, b, t; };
struct State { int tick; double y, vy; bool ground; };
using Key = std::tuple<int, long, long, bool>;
using Grid = std::map<int, std::vector<Box>>;
inline Key key(State const& s) { return {s.tick, std::lround(s.y * 100), std::lround(s.vy * 10), s.ground}; }

struct Sim {
    Grid solids, spikes;
    std::vector<double> xs{0};
    std::set<Key> dead;
    std::map<Key, int> alive; // state -> next jump tick
    double end = 0, furthest = 0;
    int stopId = 0;
    bool gaveUp = false;

    explicit Sim(std::string const& data) {
        double speeds[] = {311.58, 251.16, 387.42, 468, 576}, speed = speeds[0], last = 0, stopX = 1e12;
        std::map<int, double> portalSpeed{{200, 251.16}, {201, 311.58}, {202, 387.42}, {203, 468}, {1334, 576}};
        std::set<int> bad{10,13,35,36,47,67,84,101,111,140,141,286,660,745,747,1022,1330,1331,1332,1333,1594,1704,1751,1933};
        std::vector<std::pair<double, double>> portals;
        bool header = true;
        for (size_t a = 0; a < data.size();) {
            size_t b = std::min(data.find(';', a), data.size());
            std::unordered_map<std::string, std::string> o;
            std::string name; bool isKey = true;
            for (size_t i = a; i <= b;) {
                size_t j = std::min(data.find(',', i), b);
                auto part = data.substr(i, j - i);
                if (isKey) name = part; else o[name] = part;
                isKey = !isKey; i = j + 1;
            }
            a = b + 1;
            auto num = [&](char const* k, double def) { return o.count(k) ? std::atof(o[k].c_str()) : def; };
            if (header) {
                int s = (int)num("kA4", 0);
                if (s >= 0 && s < 5) speed = speeds[s];
                header = false; continue;
            }
            int id = (int)num("1", 0);
            double x = num("2", 0), y = num("3", 0), w = 30, h = 30;
            if (portalSpeed.count(id)) { portals.push_back({x, portalSpeed[id]}); continue; }
            if (bad.count(id)) { if (x < stopX) { stopX = x; stopId = id; } continue; }
            bool spike = id == 8 || id == 39 || id == 103 || id == 392;
            if (!spike && !(id >= 1 && id <= 7) && id != 40) continue;
            if (id == 40) h = 14;
            if (id == 8) { w = 6; h = 12; }
            if (id == 39) { w = 6; h = 5.6; }
            if (id == 103) { w = 4; h = 7.6; }
            if (id == 392) { w = 2.6; h = 4.8; }
            double sc = num("32", 1);
            if (std::lround(std::abs(num("6", 0))) % 180 == 90) std::swap(w, h);
            Box box{x - w*sc/2, x + w*sc/2, y - h*sc/2, y + h*sc/2};
            for (int c = (int)std::floor(box.l / 30); c <= (int)std::floor(box.r / 30); c++)
                (spike ? spikes : solids)[c].push_back(box);
            last = std::max(last, x);
        }
        end = stopId ? stopX - 15 : last + 90;
        std::sort(portals.begin(), portals.end());
        double x = 0; size_t p = 0;
        while (x <= end && xs.size() < 200000) {
            while (p < portals.size() && portals[p].first <= x) speed = portals[p++].second;
            x += speed / 240;
            xs.push_back(x);
        }
        end = std::min(end, x);
    }

    bool done(State const& s) const { return xs[s.tick] >= end; }

    std::optional<State> step(State const& s, bool press) const {
        double const dt = 1.0 / 240;
        double vy = std::max((press ? 603.72 : s.vy) - 2794 * dt, -810.0);
        double y = s.y + vy * dt, x = xs[s.tick + 1];
        bool ground = false;
        int c0 = (int)std::floor((x - 15) / 30), c1 = (int)std::floor((x + 15) / 30);
        if (y <= 15) { y = 15; vy = 0; ground = true; }
        for (int c = c0; c <= c1; c++) {
            auto it = solids.find(c);
            if (it == solids.end()) continue;
            for (auto& o : it->second) {
                if (!(x + 15 > o.l && x - 15 < o.r && y - 15 <= o.t && y + 15 > o.b)) continue;
                if (vy <= 0 && s.y - 15 >= o.t - 10) { y = o.t + 15; vy = 0; ground = true; }
                else if (x + 4.5 > o.l && x - 4.5 < o.r && y - 4.5 < o.t && y + 4.5 > o.b) return std::nullopt;
            }
        }
        for (int c = c0; c <= c1; c++) {
            auto it = spikes.find(c);
            if (it == spikes.end()) continue;
            for (auto& o : it->second)
                if (x + 15 > o.l && x - 15 < o.r && y - 15 < o.t && y + 15 > o.b) return std::nullopt;
        }
        return State{s.tick + 1, y, vy, ground};
    }

    // Next jump tick on a winning path (INT_MAX = no more jumps), or nothing if unbeatable.
    std::optional<int> solve(State const& start) {
        struct Node { State s; int tried; bool press; };
        auto node = [](State s, bool press) { return Node{s, 0, press}; };
        std::vector<Node> stack{node(start, false)};
        while (!stack.empty()) {
            auto& n = stack.back();
            furthest = std::max(furthest, xs[n.s.tick]);
            auto found = alive.find(key(n.s));
            if (done(n.s) || found != alive.end()) {
                int next = found != alive.end() ? found->second : INT_MAX;
                for (size_t i = stack.size() - 1; i > 0; i--) {
                    if (stack[i].press) next = stack[i-1].s.tick;
                    alive[key(stack[i-1].s)] = next;
                }
                return next;
            }
            if (dead.size() + alive.size() > 1500000) { gaveUp = true; return std::nullopt; }
            if (n.tried == (n.s.ground ? 2 : 1)) { dead.insert(key(n.s)); stack.pop_back(); continue; }
            bool press = n.tried++ == 1;
            auto next = step(n.s, press);
            if (next && !dead.count(key(*next))) stack.push_back(node(*next, press));
        }
        return std::nullopt;
    }
};

inline std::string report(std::string const& data) {
    Sim sim(data);
    State s{0, 15, 0, true};
    std::string rows;
    int count = 0;
    bool ok = false;
    while (true) {
        auto first = sim.solve(s);
        if (!first) break;
        if (*first == INT_MAX) { ok = true; break; }
        std::vector<State> run;
        std::optional<State> cur = s;
        while (cur && !sim.done(*cur)) {
            std::optional<State> n;
            if (cur->ground) n = sim.step(*cur, true);
            if (n && sim.solve(*n)) run.push_back(*cur);
            else if (!run.empty() && run.front().tick <= *first && *first <= run.back().tick) break;
            else run.clear();
            cur = sim.step(*cur, false);
        }
        if (run.empty()) break;
        rows += "Jump " + std::to_string(++count) + " (x " + std::to_string((int)sim.xs[run[0].tick]) +
            "): **" + std::to_string(run.size()) + "** ticks\n\n";
        s = *sim.step(run[run.size() / 2], true);
    }
    std::string head = "Estimates, 240 ticks per second.\n\n";
    if (sim.stopId) head += "Stopped early at unsupported object " + std::to_string(sim.stopId) + ".\n\n";
    if (sim.gaveUp) head += "Level too complex: results are partial.\n\n";
    else if (!ok) head += "No path found past x " + std::to_string((int)sim.furthest) + ".\n\n";
    else if (!count) head += "No jumps needed.\n\n";
    return head + rows;
}
}
