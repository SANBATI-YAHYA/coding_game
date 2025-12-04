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

unordered_map<int, Building> buildings;
// modules_by_type[type] = list of module building ids
unordered_map<int, vector<int>> modules_by_type;

// Need a hashable key for unordered_map with pair<int,int>
struct PairHash {
    size_t operator()(pair<int,int> const& p) const noexcept {
        // A simple hash combiner
        return std::hash<long long>()(((long long)p.first << 32) ^ (unsigned long long)p.second);
    }
};

unordered_map<pair<int,int>, Route, PairHash> routes;
unordered_map<int, Pod> pods;
unordered_map<int, int> building_tube_count; // building_id -> tube count
unordered_set<pair<int,int>, PairHash> served_routes;
unordered_set<int> used_pod_ids;
int next_pod_id_global = 1;
int turn_num = 0;
vector<pair<int,int>> planned_tubes_this_turn;

// =============================================================================
// HELPERS
// =============================================================================

void debug() {
    cerr << endl;
}
template<typename T, typename... Ts>
void debug(T first, Ts... rest) {
    cerr << first;
    ((cerr << " " << rest), ...);
    cerr << endl;
}

double distance_building(int b1_id, int b2_id) {
    const Building &b1 = buildings.at(b1_id);
    const Building &b2 = buildings.at(b2_id);
    double dx = double(b1.x - b2.x);
    double dy = double(b1.y - b2.y);
    return sqrt(dx*dx + dy*dy);
}

int tube_cost(int b1_id, int b2_id) {
    double dist = distance_building(b1_id, b2_id);
    return int(floor(dist * 10.0));
}

pair<int,int> route_key(int a, int b) {
    if (a < b) return {a, b};
    return {b, a};
}

bool route_exists(int a, int b) {
    return routes.find(route_key(a,b)) != routes.end();
}

bool can_build_tube(int a, int b) {
    if (route_exists(a,b)) return false;
    int ca = building_tube_count[a];
    int cb = building_tube_count[b];
    if (ca >= 5 || cb >= 5) return false;
    return true;
}

int find_nearest_module(int pad_id, int astro_type) {
    auto it = modules_by_type.find(astro_type);
    if (it == modules_by_type.end()) return -1;
    double best_dist = numeric_limits<double>::infinity();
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

int get_next_pod_id() {
    while (used_pod_ids.count(next_pod_id_global) && next_pod_id_global <= 500) {
        ++next_pod_id_global;
    }
    if (next_pod_id_global > 500) return -1;
    int id = next_pod_id_global;
    ++next_pod_id_global;
    return id;
}

// Geometry helpers
bool ccw(long long ax, long long ay, long long bx, long long by, long long cx, long long cy) {
    return (cy - ay) * (bx - ax) > (by - ay) * (cx - ax);
}

bool segments_intersect(long long x1, long long y1, long long x2, long long y2,
                        long long x3, long long y3, long long x4, long long y4) {
    // Sharing endpoints is allowed (not considered intersection)
    pair<long long,long long> e1a = {x1,y1};
    pair<long long,long long> e1b = {x2,y2};
    pair<long long,long long> e2a = {x3,y3};
    pair<long long,long long> e2b = {x4,y4};
    if (e1a == e2a || e1a == e2b || e1b == e2a || e1b == e2b) return false;

    bool a = ccw(x1,y1,x3,y3,x4,y4) != ccw(x2,y2,x3,y3,x4,y4);
    bool b = ccw(x1,y1,x2,y2,x3,y3) != ccw(x1,y1,x2,y2,x4,y4);
    return a && b;
}

bool tube_crosses_existing(int a, int b) {
    const Building &ba = buildings.at(a);
    const Building &bb = buildings.at(b);
    long long x1 = ba.x, y1 = ba.y, x2 = bb.x, y2 = bb.y;

    // Against existing tubes
    for (auto &kv : routes) {
        const pair<int,int> &rkey = kv.first;
        const Route &r = kv.second;
        if (r.is_teleporter) continue;
        int ra = rkey.first;
        int rb = rkey.second;
        const Building &bta = buildings.at(ra);
        const Building &btb = buildings.at(rb);
        if (segments_intersect(x1,y1,x2,y2, bta.x,bta.y, btb.x,btb.y)) return true;
    }

    // Against planned tubes this turn
    for (auto &p : planned_tubes_this_turn) {
        const Building &pA = buildings.at(p.first);
        const Building &pB = buildings.at(p.second);
        if (segments_intersect(x1,y1,x2,y2, pA.x,pA.y, pB.x,pB.y)) return true;
    }

    return false;
}

int get_pods_serving_route(int pad_id, int module_id) {
    int count = 0;
    for (auto &kv : pods) {
        const Pod &p = kv.second;
        bool has_pad = false;
        bool has_mod = false;
        for (int node : p.path) {
            if (node == pad_id) has_pad = true;
            if (node == module_id) has_mod = true;
            if (has_pad && has_mod) break;
        }
        if (has_pad && has_mod) ++count;
    }
    return count;
}

int count_astronauts_for_type(int pad_id, int astro_type) {
    auto it = buildings.find(pad_id);
    if (it == buildings.end()) return 0;
    int cnt = 0;
    for (int t : it->second.astronauts) if (t == astro_type) ++cnt;
    return cnt;
}

int choose_best_module(int pad_id, int astro_type) {
    auto it = modules_by_type.find(astro_type);
    if (it == modules_by_type.end() || it->second.empty()) return -1;

    struct Candidate { double score; double dist; int id; bool has_route; };
    vector<Candidate> cands;
    for (int mod_id : it->second) {
        double dist = distance_building(pad_id, mod_id);
        bool has_r = route_exists(pad_id, mod_id);
        double score = dist - (has_r ? 10000.0 : 0.0);
        cands.push_back({score, dist, mod_id, has_r});
    }
    sort(cands.begin(), cands.end(), [](const Candidate &a, const Candidate &b){
        if (a.score != b.score) return a.score < b.score;
        return a.dist < b.dist;
    });
    return cands.front().id;
}

int get_route_capacity(int pad_id, int module_id) {
    auto it = routes.find(route_key(pad_id, module_id));
    if (it == routes.end()) return 0;
    const Route &r = it->second;
    if (r.is_teleporter) return INT_MAX; // treat as infinite
    return r.capacity;
}

Route* get_route_info(int pad_id, int module_id) {
    auto it = routes.find(route_key(pad_id, module_id));
    if (it == routes.end()) return nullptr;
    return &it->second;
}

int upgrade_cost(int pad_id, int module_id) {
    return tube_cost(pad_id, module_id);
}

int count_all_astronauts_needing_route(int pad_id, int module_id) {
    auto pit = buildings.find(pad_id);
    auto mit = buildings.find(module_id);
    if (pit == buildings.end() || mit == buildings.end()) return 0;
    if (!pit->second.is_pad) return 0;
    int mod_type = mit->second.type;
    int cnt = 0;
    for (int t : pit->second.astronauts) if (t == mod_type) ++cnt;
    return cnt;
}

int calculate_route_demand(int pad_id, int module_id) {
    return count_all_astronauts_needing_route(pad_id, module_id);
}

bool is_route_saturated(int pad_id, int module_id, int max_capacity=3, int max_pods=3) {
    int capacity = get_route_capacity(pad_id, module_id);
    int num_pods = get_pods_serving_route(pad_id, module_id);
    return capacity >= max_capacity && num_pods >= max_pods;
}

vector<pair<int,int>> get_active_routes() {
    vector<pair<int,int>> active;
    for (auto &kv : routes) {
        int a = kv.first.first;
        int b = kv.first.second;
        auto ita = buildings.find(a);
        auto itb = buildings.find(b);
        if (ita == buildings.end() || itb == buildings.end()) continue;
        if (ita->second.is_pad && !itb->second.is_pad) active.push_back({a,b});
        else if (itb->second.is_pad && !ita->second.is_pad) active.push_back({b,a});
    }
    return active;
}

// =============================================================================
// INPUT PARSING
// =============================================================================

bool parse_turn_input(int &resources, vector<int> &new_building_ids) {
    // Returns false on EOF
    if (!(cin >> resources)) return false;

    int num_travel_routes;
    cin >> num_travel_routes;

    routes.clear();
    building_tube_count.clear();

    for (int i = 0; i < num_travel_routes; ++i) {
        int b1, b2, capacity;
        cin >> b1 >> b2 >> capacity;
        pair<int,int> key = route_key(b1,b2);
        bool is_tp = (capacity == 0);
        routes[key] = Route{capacity, is_tp};
        if (!is_tp) {
            building_tube_count[b1] += 1;
            building_tube_count[b2] += 1;
        }
    }

    int num_pods;
    cin >> num_pods;
    pods.clear();
    used_pod_ids.clear();
    for (int i = 0; i < num_pods; ++i) {
        int pod_id, num_stops;
        cin >> pod_id >> num_stops;
        Pod p;
        p.id = pod_id;
        p.path.resize(num_stops);
        for (int j = 0; j < num_stops; ++j) cin >> p.path[j];
        pods[pod_id] = p;
        used_pod_ids.insert(pod_id);
    }

    int num_new_buildings;
    cin >> num_new_buildings;
    new_building_ids.clear();

    for (int i = 0; i < num_new_buildings; ++i) {
        int module_type, building_id, x, y;
        cin >> module_type >> building_id >> x >> y;
        new_building_ids.push_back(building_id);
        if (module_type == 0) {
            int num_astronauts;
            cin >> num_astronauts;
            vector<int> astronaut_types(num_astronauts);
            for (int j = 0; j < num_astronauts; ++j) cin >> astronaut_types[j];
            Building b;
            b.id = building_id;
            b.x = x; b.y = y;
            b.type = 0;
            b.is_pad = true;
            b.astronauts = astronaut_types;
            buildings[building_id] = b;
        } else {
            Building b;
            b.id = building_id;
            b.x = x; b.y = y;
            b.type = module_type;
            b.is_pad = false;
            b.astronauts.clear();
            buildings[building_id] = b;
            // ensure module id exists in modules_by_type
            vector<int> &vec = modules_by_type[module_type];
            bool found = false;
            for (int v : vec) if (v == building_id) { found = true; break; }
            if (!found) vec.push_back(building_id);
        }
    }

    return true;
}

// =============================================================================
// STRATEGY
// =============================================================================

vector<string> decide_actions(int resources, vector<int> const& new_building_ids) {
    vector<string> actions;
    int remaining_resources = resources;
    planned_tubes_this_turn.clear();

    unordered_map<int,int> tubes_built_this_turn;
    set<pair<int,int>> upgrades_this_turn;

    // Collect needs_service
    struct Need { int pad_id; int module_id; int astro_type; int astro_count; };
    vector<Need> needs_service;

    for (auto &kv : buildings) {
        const Building &building = kv.second;
        if (!building.is_pad) continue;
        unordered_map<int,int> type_counts;
        for (int t : building.astronauts) type_counts[t] += 1;
        for (auto &tc : type_counts) {
            int astro_type = tc.first;
            int count = tc.second;
            int module_id = choose_best_module(building.id, astro_type);
            if (module_id == -1) continue;
            needs_service.push_back({building.id, module_id, astro_type, count});
        }
    }

    sort(needs_service.begin(), needs_service.end(), [](const Need &a, const Need &b){
        return a.astro_count > b.astro_count;
    });

    debug("Needs service:", (int)needs_service.size());

    // Phase 1a: Build tubes
    for (auto &item : needs_service) {
        int pad_id = item.pad_id;
        int module_id = item.module_id;
        if (route_exists(pad_id, module_id)) continue;

        int current_pad_tubes = building_tube_count[pad_id] + tubes_built_this_turn[pad_id];
        int current_mod_tubes = building_tube_count[module_id] + tubes_built_this_turn[module_id];
        if (current_pad_tubes >= 5 || current_mod_tubes >= 5) {
            debug("Tube limit reached for", pad_id, "or", module_id);
            continue;
        }
        if (tube_crosses_existing(pad_id, module_id)) {
            debug("Tube", pad_id, "-", module_id, "would cross existing tube, skipping");
            continue;
        }
        int cost = tube_cost(pad_id, module_id);
        if (cost > remaining_resources) {
            debug("Not enough resources for tube", pad_id, "-", module_id, "(cost=", cost, "have=", remaining_resources, ")");
            continue;
        }
        actions.push_back("TUBE " + to_string(pad_id) + " " + to_string(module_id));
        remaining_resources -= cost;
        tubes_built_this_turn[pad_id] += 1;
        tubes_built_this_turn[module_id] += 1;
        planned_tubes_this_turn.push_back({pad_id, module_id});
        debug("Building tube", pad_id, "-", module_id, "(cost=", cost, ")");
    }

    // Phase 1b: Create initial pods (at least 1 per route)
    for (auto &item : needs_service) {
        int pad_id = item.pad_id;
        int module_id = item.module_id;
        pair<int,int> route_pair = route_key(pad_id, module_id);

        bool tube_exists = route_exists(pad_id, module_id);
        if (!tube_exists) {
            // check planned tubes this turn (unordered direction)
            bool planned = false;
            for (auto &p : planned_tubes_this_turn) {
                if ((p.first == pad_id && p.second == module_id) || (p.first == module_id && p.second == pad_id)) {
                    planned = true; break;
                }
            }
            tube_exists = planned;
        }
        if (!tube_exists) continue;
        int existing_pods = get_pods_serving_route(pad_id, module_id);
        if (existing_pods >= 1) continue;
        if (served_routes.count(route_pair)) continue;
        if (remaining_resources < 1000) continue;
        int pod_id = get_next_pod_id();
        if (pod_id == -1) {
            debug("No more pod IDs available");
            continue;
        }
        actions.push_back("POD " + to_string(pod_id) + " " + to_string(pad_id) + " " + to_string(module_id) + " " + to_string(pad_id));
        remaining_resources -= 1000;
        used_pod_ids.insert(pod_id);
        served_routes.insert(route_pair);
        debug("Created initial pod", pod_id, ":", pad_id, "->", module_id, "->", pad_id);
    }

    // Phase 2: Optimization layer
    vector<pair<int,int>> active_routes = get_active_routes();
    for (auto &p : planned_tubes_this_turn) {
        bool present = false;
        for (auto &q : active_routes) {
            if ((q.first == p.first && q.second == p.second) || (q.first == p.second && q.second == p.first)) { present = true; break; }
        }
        if (!present) {
            auto ba_it = buildings.find(p.first);
            auto bb_it = buildings.find(p.second);
            if (ba_it != buildings.end() && bb_it != buildings.end()) {
                if (ba_it->second.is_pad) active_routes.push_back({p.first, p.second});
                else active_routes.push_back({p.second, p.first});
            }
        }
    }

    struct RD { int pad_id; int module_id; int demand; int capacity; int num_pods; };
    vector<RD> route_demands;
    for (auto &pr : active_routes) {
        int pad_id = pr.first;
        int module_id = pr.second;
        int demand = calculate_route_demand(pad_id, module_id);
        int capacity = get_route_capacity(pad_id, module_id);
        int num_pods = get_pods_serving_route(pad_id, module_id);
        route_demands.push_back({pad_id, module_id, demand, capacity, num_pods});
    }
    sort(route_demands.begin(), route_demands.end(), [](const RD &a, const RD &b){
        return a.demand > b.demand;
    });

    debug("Active routes for optimization:", (int)route_demands.size());
    for (size_t i = 0; i < route_demands.size() && i < 5; ++i) {
        auto &rd = route_demands[i];
        debug("  Route", rd.pad_id, "->", rd.module_id, ": demand=", rd.demand, ", cap=", rd.capacity, ", pods=", rd.num_pods);
    }

    int optimization_rounds = 0;
    int max_optimization_rounds = 10;
    while (remaining_resources >= 1000 && optimization_rounds < max_optimization_rounds) {
        ++optimization_rounds;
        bool made_improvement = false;
        for (auto &rd : route_demands) {
            int pad_id = rd.pad_id;
            int module_id = rd.module_id;
            pair<int,int> route_pair = route_key(pad_id, module_id);

            int current_capacity = get_route_capacity(pad_id, module_id);
            int current_pods = get_pods_serving_route(pad_id, module_id);
            int demand = rd.demand;
            if (demand == 0) continue;

            int ideal_capacity = max(1, (demand + 9) / 10);
            int ideal_pods = max(1, (demand + 4) / 5);
            int max_capacity = min(ideal_capacity, 4);
            int max_pods = min(ideal_pods, 5);

            // Upgrade capacity if possible (only for existing tubes)
            if (current_capacity < max_capacity && current_capacity > 0) {
                if (!upgrades_this_turn.count(route_pair)) {
                    int cost = upgrade_cost(pad_id, module_id);
                    if (cost <= remaining_resources) {
                        actions.push_back("UPGRADE " + to_string(pad_id) + " " + to_string(module_id));
                        remaining_resources -= cost;
                        upgrades_this_turn.insert(route_pair);
                        rd.capacity = current_capacity + 1;
                        made_improvement = true;
                        debug("Upgrading tube", pad_id, "-", module_id, "(cost=", cost, ", new_cap=", current_capacity + 1, ")");
                        continue;
                    }
                }
            }

            // Add pods
            if (current_pods < max_pods) {
                if (remaining_resources >= 1000) {
                    int pod_id = get_next_pod_id();
                    if (pod_id != -1) {
                        actions.push_back("POD " + to_string(pod_id) + " " + to_string(pad_id) + " " + to_string(module_id) + " " + to_string(pad_id));
                        remaining_resources -= 1000;
                        used_pod_ids.insert(pod_id);
                        rd.num_pods = current_pods + 1;
                        made_improvement = true;
                        debug("Adding pod", pod_id, "to route", pad_id, "-", module_id, "(now", current_pods + 1, "pods)");
                        continue;
                    }
                }
            }
        }
        if (!made_improvement) {
            debug("No more improvements possible, stopping optimization");
            break;
        }
    }

    debug("Optimization complete after", optimization_rounds, "rounds, remaining resources:", remaining_resources);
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

        int resources;
        vector<int> new_building_ids;
        if (!parse_turn_input(resources, new_building_ids)) break;

        debug("Resources:", resources);
        debug("Buildings:", (int)buildings.size());
        debug("Routes:", (int)routes.size());
        debug("Pods:", (int)pods.size());
        debug("New buildings this turn:", "[", (new_building_ids.empty() ? 0 : (int)new_building_ids.size()), "]");

        vector<string> actions = decide_actions(resources, new_building_ids);

        if (!actions.empty()) {
            // join with ';'
            for (size_t i = 0; i < actions.size(); ++i) {
                if (i) cout << ";";
                cout << actions[i];
            }
            cout << "\n";
        } else {
            cout << "WAIT\n";
        }
    }

    return 0;
}