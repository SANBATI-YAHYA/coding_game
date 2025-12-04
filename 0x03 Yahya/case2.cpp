#include <bits/stdc++.h>
using namespace std;

// =============================================================================
// GLOBAL STATE (persists between turns)
// =============================================================================

struct Building {
    int id;
    int x, y;
    int type;           // 0 = landing pad, 1-20 = module type
    bool is_pad;
    vector<int> astronauts; // only for pads
};

struct Route {
    int capacity;       // 0 = teleporter, >0 = tube capacity
    bool is_teleporter;
};

struct Pod {
    int id;
    vector<int> path;
};

// Hash for pair<int,int>
struct PairHash {
    size_t operator()(const pair<int,int>& p) const noexcept {
        return ( (size_t)p.first << 32 ) ^ (size_t)p.second;
    }
};

// Global containers
unordered_map<int, Building> buildings;
unordered_map<int, vector<int>> modules_by_type;     // modules_by_type[type] = list of module ids
unordered_map<pair<int,int>, Route, PairHash> routes;
unordered_map<int, Pod> pods;
unordered_map<int, int> building_tube_count;         // building_id -> tube count
unordered_set<pair<int,int>, PairHash> served_routes;
unordered_set<int> used_pod_ids;
vector<pair<int,int>> planned_tubes_this_turn;

// Teleporters tracking
unordered_set<int> has_teleporter;
int total_teleporters_built = 0;

// Pod id
int next_pod_id = 1;

// Turn
int turn_num = 0;

// =============================================================================
// STRATEGY CONSTANTS
// =============================================================================

const int POD_COST         = 1000;
const int TELEPORTER_COST  = 5000;
const double RESOURCE_RESERVE_RATIO = 0.10;   // keep 10% of initial
const int MIN_RESOURCE_RESERVE = 500;
const int MAX_TP_PER_TURN  = 3;
const int MAX_TP_TOTAL     = 25;

// Debug
template<typename... Args>
void debug(Args&&... args) {
    ((cerr << std::forward<Args>(args) << " "), ...);
    cerr << "\n";
}

// =============================================================================
// GEOMETRY & BASIC HELPERS
// =============================================================================

double distance_building(int b1_id, int b2_id) {
    const Building &b1 = buildings.at(b1_id);
    const Building &b2 = buildings.at(b2_id);
    long long dx = (long long)b1.x - b2.x;
    long long dy = (long long)b1.y - b2.y;
    return sqrt((double)dx*dx + (double)dy*dy);
}

int tube_cost(int b1_id, int b2_id) {
    double dist = distance_building(b1_id, b2_id);
    return (int)floor(dist * 10.0);
}

pair<int,int> route_key(int a, int b) {
    return (a < b) ? make_pair(a,b) : make_pair(b,a);
}

bool route_exists(int a, int b) {
    return routes.find(route_key(a,b)) != routes.end();
}

bool can_build_tube(int a, int b) {
    if (route_exists(a,b)) return false;
    if (building_tube_count[a] >= 5) return false;
    if (building_tube_count[b] >= 5) return false;
    return true;
}

// ccw & segment intersection
static inline long long ccw(long long ax, long long ay,
                            long long bx, long long by,
                            long long cx, long long cy) {
    return (cy - ay) * (bx - ax) - (by - ay) * (cx - ax);
}

bool segments_intersect(long long x1, long long y1, long long x2, long long y2,
                        long long x3, long long y3, long long x4, long long y4) {
    // share endpoints allowed
    if ((x1==x3 && y1==y3) || (x1==x4 && y1==y4) ||
        (x2==x3 && y2==y3) || (x2==x4 && y2==y4)) {
        return false;
    }

    long long d1 = ccw(x1,y1,x3,y3,x4,y4);
    long long d2 = ccw(x2,y2,x3,y3,x4,y4);
    long long d3 = ccw(x1,y1,x2,y2,x3,y3);
    long long d4 = ccw(x1,y1,x2,y2,x4,y4);

    bool cond1 = (d1>0 && d2<0) || (d1<0 && d2>0);
    bool cond2 = (d3>0 && d4<0) || (d3<0 && d4>0);
    return cond1 && cond2;
}

bool tube_crosses_existing(int a, int b) {
    const Building &ba = buildings.at(a);
    const Building &bb = buildings.at(b);
    long long x1 = ba.x, y1 = ba.y, x2 = bb.x, y2 = bb.y;

    // existing tubes
    for (auto &kv : routes) {
        const auto &rk = kv.first;
        const Route &r = kv.second;
        if (r.is_teleporter) continue;
        const Building &b1 = buildings.at(rk.first);
        const Building &b2 = buildings.at(rk.second);
        if (segments_intersect(x1,y1,x2,y2, b1.x,b1.y, b2.x,b2.y))
            return true;
    }

    // planned tubes
    for (auto &p : planned_tubes_this_turn) {
        const Building &b1 = buildings.at(p.first);
        const Building &b2 = buildings.at(p.second);
        if (segments_intersect(x1,y1,x2,y2, b1.x,b1.y, b2.x,b2.y))
            return true;
    }

    return false;
}

int get_next_pod_id() {
    while (next_pod_id <= 500 && used_pod_ids.count(next_pod_id))
        ++next_pod_id;
    if (next_pod_id > 500) return -1;
    int id = next_pod_id;
    ++next_pod_id;
    return id;
}

// =============================================================================
// STRATEGY HELPERS
// =============================================================================

int find_nearest_module(int pad_id, int astro_type) {
    auto it = modules_by_type.find(astro_type);
    if (it == modules_by_type.end() || it->second.empty()) return -1;
    double best_dist = 1e30;
    int best = -1;
    for (int mod_id : it->second) {
        double d = distance_building(pad_id, mod_id);
        if (d < best_dist) {
            best_dist = d;
            best = mod_id;
        }
    }
    return best;
}

int count_astronauts_for_type(int pad_id, int astro_type) {
    auto it = buildings.find(pad_id);
    if (it == buildings.end()) return 0;
    const Building &b = it->second;
    int cnt = 0;
    for (int t : b.astronauts) if (t == astro_type) ++cnt;
    return cnt;
}

// Choose best module: prefer existing route, then closest
int choose_best_module(int pad_id, int astro_type) {
    auto it = modules_by_type.find(astro_type);
    if (it == modules_by_type.end() || it->second.empty()) return -1;

    struct Cand {
        double score;
        double dist;
        int mod_id;
    };
    vector<Cand> cands;

    for (int mod_id : it->second) {
        double dist = distance_building(pad_id, mod_id);
        bool has_r = route_exists(pad_id, mod_id);
        double score = dist - (has_r ? 10000.0 : 0.0);
        cands.push_back({score, dist, mod_id});
    }
    sort(cands.begin(), cands.end(), [](const Cand &a, const Cand &b){
        if (a.score != b.score) return a.score < b.score;
        return a.dist < b.dist;
    });
    return cands.empty() ? -1 : cands.front().mod_id;
}

int get_route_capacity(int a, int b) {
    auto it = routes.find(route_key(a,b));
    if (it == routes.end()) return 0;
    if (it->second.is_teleporter) return INT_MAX;
    return it->second.capacity;
}

bool is_teleporter_route(int a, int b) {
    auto it = routes.find(route_key(a,b));
    if (it == routes.end()) return false;
    return it->second.is_teleporter;
}

int upgrade_cost(int a, int b) {
    return tube_cost(a, b);
}

int count_all_astronauts_needing_module(int pad_id, int module_id) {
    auto pit = buildings.find(pad_id);
    auto mit = buildings.find(module_id);
    if (pit == buildings.end() || mit == buildings.end()) return 0;
    const Building &pad = pit->second;
    const Building &mod = mit->second;
    if (!pad.is_pad) return 0;
    int mod_type = mod.type;
    int cnt = 0;
    for (int t : pad.astronauts) if (t == mod_type) ++cnt;
    return cnt;
}

vector<pair<int,int>> get_active_routes() {
    vector<pair<int,int>> active;
    for (auto &kv : routes) {
        int a = kv.first.first;
        int b = kv.first.second;
        auto ita = buildings.find(a);
        auto itb = buildings.find(b);
        if (ita == buildings.end() || itb == buildings.end()) continue;
        const Building &ba = ita->second;
        const Building &bb = itb->second;
        if (ba.is_pad && !bb.is_pad) active.emplace_back(a,b);
        else if (bb.is_pad && !ba.is_pad) active.emplace_back(b,a);
    }
    return active;
}

int get_pods_serving_route(int pad_id, int module_id) {
    int cnt = 0;
    for (auto &kv : pods) {
        const Pod &p = kv.second;
        bool has_pad = false, has_mod = false;
        for (int x : p.path) {
            if (x == pad_id) has_pad = true;
            if (x == module_id) has_mod = true;
            if (has_pad && has_mod) break;
        }
        if (has_pad && has_mod) ++cnt;
    }
    return cnt;
}

int get_resource_reserve(int initial_resources) {
    int r = max(MIN_RESOURCE_RESERVE, (int)(initial_resources * RESOURCE_RESERVE_RATIO));
    return min(r, 2000);
}

int calculate_pod_throughput_need(int demand, int capacity) {
    if (capacity == 0) return 0;
    if (capacity == INT_MAX) capacity = 10;
    int pods_for_demand = max(1, (demand + 4) / 5);
    int pods_for_capacity = capacity;
    return min({pods_for_demand, pods_for_capacity, 5});
}

// Decide if teleporter is better on this long/high-demand route
bool should_use_teleporter(int pad_id, int module_id, int resources) {
    if (has_teleporter.count(pad_id) || has_teleporter.count(module_id)) return false;
    if (total_teleporters_built >= MAX_TP_TOTAL) return false;

    int demand = count_all_astronauts_needing_module(pad_id, module_id);
    int t_cost = tube_cost(pad_id, module_id);

    // Teleporter is worth if tube is expensive & demand high
    if (t_cost > (int)(TELEPORTER_COST * 0.4) && demand >= 5) {
        if (resources >= TELEPORTER_COST + POD_COST + MIN_RESOURCE_RESERVE)
            return true;
    }
    // Or tube more expensive than teleporter
    if (t_cost > TELEPORTER_COST) {
        if (resources >= TELEPORTER_COST + POD_COST + MIN_RESOURCE_RESERVE)
            return true;
    }
    return false;
}

// =============================================================================
// TELEPORTER BUILDING PHASE
// =============================================================================

struct NeedItem {
    int pad_id;
    int module_id;
    int astro_type;
    int astro_count;
    double priority;
    int total_demand;
};

pair<vector<string>, int> build_teleporters_phase(int remaining_resources,
                                                  const vector<NeedItem>& unique_needs) {
    vector<string> actions;
    int teleporters_this_turn = 0;

    vector<NeedItem> sorted = unique_needs;
    sort(sorted.begin(), sorted.end(), [](const NeedItem& a, const NeedItem& b){
        int da = (a.total_demand > 0 ? a.total_demand : a.astro_count);
        int db = (b.total_demand > 0 ? b.total_demand : b.astro_count);
        return da > db;
    });

    debug("  Teleporter phase: checking", (int)sorted.size(), "routes...");

    for (auto &item : sorted) {
        if (teleporters_this_turn >= MAX_TP_PER_TURN) break;
        if (total_teleporters_built >= MAX_TP_TOTAL) break;
        if (remaining_resources < TELEPORTER_COST) break;

        int pad_id = item.pad_id;
        int module_id = item.module_id;
        int demand = (item.total_demand ? item.total_demand : item.astro_count);

        if (route_exists(pad_id, module_id)) continue;
        if (has_teleporter.count(pad_id) || has_teleporter.count(module_id)) continue;

        ostringstream oss;
        oss << "TELEPORT " << pad_id << " " << module_id;
        actions.push_back(oss.str());

        remaining_resources -= TELEPORTER_COST;
        has_teleporter.insert(pad_id);
        has_teleporter.insert(module_id);
        ++teleporters_this_turn;
        ++total_teleporters_built;

        debug("  Built TELEPORT", pad_id, module_id, "demand=", demand, "total_tp=", total_teleporters_built);
    }

    return {actions, remaining_resources};
}

// =============================================================================
// INPUT PARSING
// =============================================================================

pair<int, vector<int>> parse_turn_input() {
    int resources;
    if (!(cin >> resources)) {
        exit(0);
    }

    int num_travel_routes;
    cin >> num_travel_routes;
    routes.clear();
    building_tube_count.clear();

    for (int i = 0; i < num_travel_routes; ++i) {
        int b1, b2, cap;
        cin >> b1 >> b2 >> cap;
        auto key = route_key(b1,b2);
        bool is_tp = (cap == 0);
        routes[key] = {cap, is_tp};
        if (!is_tp) {
            building_tube_count[b1]++;
            building_tube_count[b2]++;
        }
    }

    int num_pods;
    cin >> num_pods;
    pods.clear();
    used_pod_ids.clear();
    for (int i = 0; i < num_pods; ++i) {
        int id, stops;
        cin >> id >> stops;
        Pod p;
        p.id = id;
        p.path.resize(stops);
        for (int j = 0; j < stops; ++j) cin >> p.path[j];
        pods[id] = p;
        used_pod_ids.insert(id);
    }

    int num_new_buildings;
    cin >> num_new_buildings;
    vector<int> new_buildings;
    new_buildings.reserve(num_new_buildings);

    for (int i = 0; i < num_new_buildings; ++i) {
        int module_type, bid, x, y;
        cin >> module_type >> bid >> x >> y;
        new_buildings.push_back(bid);

        if (module_type == 0) {
            int n;
            cin >> n;
            vector<int> astro(n);
            for (int j = 0; j < n; ++j) cin >> astro[j];
            buildings[bid] = {bid, x, y, 0, true, astro};
        } else {
            buildings[bid] = {bid, x, y, module_type, false, {}};
            auto &vec = modules_by_type[module_type];
            if (find(vec.begin(), vec.end(), bid) == vec.end())
                vec.push_back(bid);
        }
    }

    return {resources, new_buildings};
}

// =============================================================================
// MAIN STRATEGY
// =============================================================================

vector<string> decide_actions(int resources, const vector<int>& /*new_buildings*/) {
    vector<string> actions;
    int remaining_resources = resources;
    int initial_resources = resources;
    int reserve = get_resource_reserve(initial_resources);

    planned_tubes_this_turn.clear();
    unordered_map<int,int> tubes_built_this_turn;
    unordered_set<pair<int,int>, PairHash> teleporters_built_this_turn;
    unordered_set<pair<int,int>, PairHash> upgrades_this_turn;

    // -------- PHASE 1: Collect needs --------
    debug("Phase 1: collect needs");

    vector<NeedItem> needs;

    for (auto &kv : buildings) {
        const Building &b = kv.second;
        if (!b.is_pad) continue;

        unordered_map<int,int> type_counts;
        for (int t : b.astronauts) type_counts[t]++;

        for (auto &tc : type_counts) {
            int astro_type = tc.first;
            int cnt = tc.second;
            int mod_id = choose_best_module(b.id, astro_type);
            if (mod_id == -1) continue;

            double priority = cnt * 100.0;
            double dist = distance_building(b.id, mod_id);
            if (dist > 0) priority += 1000.0 / dist;
            int cost = tube_cost(b.id, mod_id);
            if (cost > 0) priority += (cnt * 50.0) / (double)cost;

            needs.push_back({b.id, mod_id, astro_type, cnt, priority, 0});
        }
    }

    sort(needs.begin(), needs.end(), [](const NeedItem &a, const NeedItem &b){
        return a.priority > b.priority;
    });

    unordered_set<pair<int,int>, PairHash> seen;
    vector<NeedItem> unique_needs;
    for (auto &it : needs) {
        auto key = route_key(it.pad_id, it.module_id);
        if (seen.count(key)) continue;
        seen.insert(key);
        it.total_demand = count_all_astronauts_needing_module(it.pad_id, it.module_id);
        unique_needs.push_back(it);
    }

    debug("  unique routes:", (int)unique_needs.size());

    // -------- PHASE 1.5: Pre-teleporters --------
    debug("Phase 1.5: teleporters");

    {
        auto res = build_teleporters_phase(remaining_resources, unique_needs);
        auto &tp_actions = res.first;
        remaining_resources = res.second;
        actions.insert(actions.end(), tp_actions.begin(), tp_actions.end());
        // mark those teleporters in routes map as 0-cap routes:
        for (auto &s : tp_actions) {
            // "TELEPORT a b"
            istringstream iss(s);
            string cmd; int a,b;
            iss >> cmd >> a >> b;
            routes[route_key(a,b)] = {0,true};
            teleporters_built_this_turn.insert(route_key(a,b));
        }
    }

    // -------- PHASE 2: Tubes (with teleporter decision & reserves) --------
    debug("Phase 2: tubes / extra teleporters");

    for (auto &it : unique_needs) {
        int pad_id = it.pad_id;
        int mod_id = it.module_id;
        int demand = it.total_demand;

        if (route_exists(pad_id, mod_id)) continue;

        int t_cost = tube_cost(pad_id, mod_id);
        bool use_tp = should_use_teleporter(pad_id, mod_id, remaining_resources);

        if (use_tp) {
            if (remaining_resources < TELEPORTER_COST + reserve) continue;
            if (has_teleporter.count(pad_id) || has_teleporter.count(mod_id)) continue;
            if (total_teleporters_built >= MAX_TP_TOTAL) continue;

            ostringstream oss;
            oss << "TELEPORT " << pad_id << " " << mod_id;
            actions.push_back(oss.str());
            remaining_resources -= TELEPORTER_COST;
            has_teleporter.insert(pad_id);
            has_teleporter.insert(mod_id);
            routes[route_key(pad_id,mod_id)] = {0,true};
            teleporters_built_this_turn.insert(route_key(pad_id,mod_id));
            ++total_teleporters_built;
            debug("  extra TELEPORT", pad_id, mod_id, "cost", TELEPORTER_COST);
        } else {
            int cur_tubes_pad = building_tube_count[pad_id] + tubes_built_this_turn[pad_id];
            int cur_tubes_mod = building_tube_count[mod_id] + tubes_built_this_turn[mod_id];
            if (cur_tubes_pad >= 5 || cur_tubes_mod >= 5) continue;
            if (tube_crosses_existing(pad_id, mod_id)) continue;

            // keep a bit of budget for pods later
            if (t_cost > remaining_resources - reserve - POD_COST) {
                if (t_cost > remaining_resources - POD_COST) continue;
            }

            ostringstream oss;
            oss << "TUBE " << pad_id << " " << mod_id;
            actions.push_back(oss.str());
            remaining_resources -= t_cost;
            tubes_built_this_turn[pad_id]++;
            tubes_built_this_turn[mod_id]++;
            planned_tubes_this_turn.emplace_back(pad_id, mod_id);
            debug("  TUBE", pad_id, mod_id, "cost", t_cost, "demand", demand);
        }
    }

    // -------- PHASE 3: initial pods (1 per route) --------
    debug("Phase 3: initial pods");

    sort(unique_needs.begin(), unique_needs.end(), [](const NeedItem&a,const NeedItem&b){
        return a.total_demand > b.total_demand;
    });

    for (auto &it : unique_needs) {
        int pad_id = it.pad_id;
        int mod_id = it.module_id;
        auto rk = route_key(pad_id, mod_id);

        bool has_route_now = route_exists(pad_id, mod_id) ||
                             teleporters_built_this_turn.count(rk);
        if (!has_route_now) {
            for (auto &p : planned_tubes_this_turn) {
                if ((p.first==pad_id && p.second==mod_id) || (p.first==mod_id && p.second==pad_id)) {
                    has_route_now = true;
                    break;
                }
            }
        }
        if (!has_route_now) continue;

        int existing_pods = get_pods_serving_route(pad_id, mod_id);
        if (existing_pods >= 1) {
            served_routes.insert(rk);
            continue;
        }
        if (served_routes.count(rk)) continue;
        if (remaining_resources < POD_COST) continue;

        int pid = get_next_pod_id();
        if (pid == -1) break;

        ostringstream oss;
        oss << "POD " << pid << " " << pad_id << " " << mod_id << " " << pad_id;
        actions.push_back(oss.str());
        remaining_resources -= POD_COST;
        used_pod_ids.insert(pid);
        served_routes.insert(rk);
        debug("  initial POD", pid, "on", pad_id, "-", mod_id);
    }

    // -------- PHASE 4: optimization (pods + upgrades) --------
    debug("Phase 4: optimization");

    int avail_for_opt = remaining_resources - reserve;
    if (avail_for_opt < POD_COST) {
        debug("  skip optimization, only", avail_for_opt, "above reserve");
        return actions;
    }

    // Build list of routes pad->module
    vector<pair<int,int>> active_routes = get_active_routes();
    for (auto &p : planned_tubes_this_turn) {
        int a = p.first, b = p.second;
        auto ita = buildings.find(a);
        auto itb = buildings.find(b);
        if (ita!=buildings.end() && ita->second.is_pad) {
            if (find(active_routes.begin(), active_routes.end(), make_pair(a,b)) == active_routes.end())
                active_routes.emplace_back(a,b);
        } else if (itb!=buildings.end() && itb->second.is_pad) {
            if (find(active_routes.begin(), active_routes.end(), make_pair(b,a)) == active_routes.end())
                active_routes.emplace_back(b,a);
        }
    }

    struct RouteStat {
        int pad_id;
        int mod_id;
        int demand;
        int capacity;
        int num_pods;
        bool is_tp;
        double eff; // demand per pod
    };

    vector<RouteStat> stats;
    for (auto &p : active_routes) {
        int pad_id = p.first;
        int mod_id = p.second;
        int demand = count_all_astronauts_needing_module(pad_id, mod_id);
        if (demand <= 0) continue;
        int cap = get_route_capacity(pad_id, mod_id);
        int npods = get_pods_serving_route(pad_id, mod_id);
        bool tp = is_teleporter_route(pad_id, mod_id);
        stats.push_back({
            pad_id, mod_id, demand,
            (cap == INT_MAX ? 99 : cap),
            npods,
            tp,
            (double)demand / max(1, npods)
        });
    }

    sort(stats.begin(), stats.end(), [](const RouteStat&a,const RouteStat&b){
        return a.eff > b.eff;
    });

    int max_rounds = 8;
    for (int r = 0; r < max_rounds; ++r) {
        bool improved = false;
        int available = remaining_resources - reserve;
        if (available < POD_COST) break;

        for (auto &rs : stats) {
            int pad_id = rs.pad_id;
            int mod_id = rs.mod_id;
            int demand = rs.demand;
            auto rk = route_key(pad_id, mod_id);

            int capacity = rs.capacity;
            int npods = rs.num_pods;
            int ideal_pods = calculate_pod_throughput_need(demand, capacity);

            // add pods
            if (npods < ideal_pods && npods < capacity) {
                if (remaining_resources - reserve >= POD_COST) {
                    int pid = get_next_pod_id();
                    if (pid != -1) {
                        ostringstream oss;
                        oss << "POD " << pid << " " << pad_id << " " << mod_id << " " << pad_id;
                        actions.push_back(oss.str());
                        remaining_resources -= POD_COST;
                        used_pod_ids.insert(pid);
                        rs.num_pods++;
                        rs.eff = (double)rs.demand / max(1, rs.num_pods);
                        improved = true;
                        debug("  opt POD", pid, "on", pad_id, "-", mod_id,
                              "pods now", rs.num_pods);
                        continue;
                    }
                }
            }

            // upgrade capacity if needed & cheap
            if (!rs.is_tp && capacity < ideal_pods && capacity < 4) {
                if (!upgrades_this_turn.count(rk)) {
                    int cost = upgrade_cost(pad_id, mod_id);
                    if (remaining_resources - reserve >= cost + POD_COST) {
                        ostringstream oss;
                        oss << "UPGRADE " << pad_id << " " << mod_id;
                        actions.push_back(oss.str());
                        remaining_resources -= cost;
                        upgrades_this_turn.insert(rk);
                        rs.capacity++;
                        improved = true;
                        debug("  opt UPGRADE", pad_id, "-", mod_id,
                              "cap now", rs.capacity);
                        continue;
                    }
                }
            }
        }

        if (!improved) break;
        sort(stats.begin(), stats.end(), [](const RouteStat&a,const RouteStat&b){
            return a.eff > b.eff;
        });
    }

    debug("end Phase 4, remaining:", remaining_resources);
    return actions;
}

// =============================================================================
// MAIN
// =============================================================================

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    while (true) {
        ++turn_num;
        debug("=== TURN", turn_num, "===");

        auto input = parse_turn_input();
        int resources = input.first;
        const vector<int> &new_buildings = input.second;

        debug("Resources:", resources,
              "Buildings:", (int)buildings.size(),
              "Routes:", (int)routes.size(),
              "Pods:", (int)pods.size(),
              "New buildings:", (int)new_buildings.size());

        vector<string> actions = decide_actions(resources, new_buildings);

        if (!actions.empty()) {
            for (size_t i = 0; i < actions.size(); ++i) {
                if (i) cout << ";";
                cout << actions[i];
            }
            cout << "\n";
        } else {
            cout << "WAIT\n";
        }
        cout.flush();
    }

    return 0;
}