import sys
import math
from collections import defaultdict

# =============================================================================
# GLOBAL STATE (persists between turns)
# =============================================================================

# buildings[id] = {
#   'id': int,
#   'x': int,
#   'y': int,
#   'type': int,        # 0 = landing pad, 1-20 = module type
#   'is_pad': bool,
#   'astronauts': list  # list of astronaut types (only for pads)
# }
buildings = {}

# modules_by_type[type] = list of module building ids
# Fast lookup: which modules exist for a given astronaut type
modules_by_type = defaultdict(list)

# routes[(a, b)] = {
#   'capacity': int,    # 0 = teleporter, >0 = tube capacity
#   'is_teleporter': bool
# }
# Note: stored with (min(a,b), max(a,b)) as key for consistency
routes = {}

# pods[id] = {
#   'id': int,
#   'path': list of building ids
# }
pods = {}

# Track which buildings have tubes (for the 5-tube limit)
# building_tube_count[id] = number of tubes connected
building_tube_count = defaultdict(int)

# Track (pad_id, module_id) pairs that already have a pod serving them
# This prevents creating duplicate pods for the same route
served_routes = set()

# Track used pod IDs (valid range: 1-500)
used_pod_ids = set()

# Next pod ID to try
next_pod_id = 1

# Current turn number
turn = 0

# Tubes we plan to build this turn (for crossing checks within same turn)
planned_tubes_this_turn = []

# =============================================================================
# HELPER FUNCTIONS
# =============================================================================

def debug(*args):
    """Print debug info to stderr (won't affect game output)."""
    print(*args, file=sys.stderr, flush=True)


def distance(b1_id, b2_id):
    """Euclidean distance between two buildings."""
    b1 = buildings[b1_id]
    b2 = buildings[b2_id]
    return math.sqrt((b1['x'] - b2['x'])**2 + (b1['y'] - b2['y'])**2)


def tube_cost(b1_id, b2_id):
    """Cost to build a tube between two buildings (10 per km, rounded down)."""
    dist = distance(b1_id, b2_id)
    return math.floor(dist * 10)


def route_key(a, b):
    """Canonical key for a route (smaller id first)."""
    return (min(a, b), max(a, b))


def route_exists(a, b):
    """Check if a route (tube or teleporter) exists between a and b."""
    return route_key(a, b) in routes


def can_build_tube(a, b):
    """Check if we can build a tube between a and b (5-tube limit)."""
    if route_exists(a, b):
        return False
    if building_tube_count[a] >= 5 or building_tube_count[b] >= 5:
        return False
    return True


def find_nearest_module(pad_id, astro_type):
    """
    Find the nearest module of the given type to the pad.
    Returns module_id or None if no module of that type exists.
    """
    if astro_type not in modules_by_type or not modules_by_type[astro_type]:
        return None
    
    best_module = None
    best_dist = float('inf')
    
    for mod_id in modules_by_type[astro_type]:
        dist = distance(pad_id, mod_id)
        if dist < best_dist:
            best_dist = dist
            best_module = mod_id
    
    return best_module


def get_next_pod_id():
    """Get the next available pod ID (1-500)."""
    global next_pod_id
    while next_pod_id in used_pod_ids and next_pod_id <= 500:
        next_pod_id += 1
    if next_pod_id > 500:
        return None  # No more pod IDs available
    pod_id = next_pod_id
    next_pod_id += 1
    return pod_id


def segments_intersect(x1, y1, x2, y2, x3, y3, x4, y4):
    """
    Check if segment (x1,y1)-(x2,y2) intersects segment (x3,y3)-(x4,y4).
    Returns True if they cross (not just touch at endpoints).
    """
    def ccw(ax, ay, bx, by, cx, cy):
        return (cy - ay) * (bx - ax) > (by - ay) * (cx - ax)
    
    # Check if segments share an endpoint (allowed)
    endpoints1 = {(x1, y1), (x2, y2)}
    endpoints2 = {(x3, y3), (x4, y4)}
    if endpoints1 & endpoints2:
        return False  # Sharing endpoint is OK
    
    if (ccw(x1, y1, x3, y3, x4, y4) != ccw(x2, y2, x3, y3, x4, y4) and
        ccw(x1, y1, x2, y2, x3, y3) != ccw(x1, y1, x2, y2, x4, y4)):
        return True
    return False


def tube_crosses_existing(a, b):
    """Check if a new tube from a to b would cross any existing tube or planned tube this turn."""
    b1 = buildings[a]
    b2 = buildings[b]
    x1, y1 = b1['x'], b1['y']
    x2, y2 = b2['x'], b2['y']
    
    # Check against existing tubes
    for (ra, rb), route in routes.items():
        if route['is_teleporter']:
            continue  # Teleporters don't block
        ba = buildings[ra]
        bb = buildings[rb]
        x3, y3 = ba['x'], ba['y']
        x4, y4 = bb['x'], bb['y']
        if segments_intersect(x1, y1, x2, y2, x3, y3, x4, y4):
            return True
    
    # Check against tubes planned this turn
    for (pa, pb) in planned_tubes_this_turn:
        ba = buildings[pa]
        bb = buildings[pb]
        x3, y3 = ba['x'], ba['y']
        x4, y4 = bb['x'], bb['y']
        if segments_intersect(x1, y1, x2, y2, x3, y3, x4, y4):
            return True
    
    return False


def get_pods_serving_route(pad_id, module_id):
    """Count how many existing pods serve the route between pad and module."""
    count = 0
    for pod in pods.values():
        path = pod['path']
        # Check if pod visits both pad and module
        if pad_id in path and module_id in path:
            count += 1
    return count


def count_astronauts_for_type(pad_id, astro_type):
    """Count how many astronauts of a specific type are on a pad."""
    building = buildings[pad_id]
    return sum(1 for t in building['astronauts'] if t == astro_type)


def choose_best_module(pad_id, astro_type):
    """
    Choose the best module for a given astronaut type from a pad.
    Currently: nearest module.
    Future: could factor in load balancing, existing connections, etc.
    """
    if astro_type not in modules_by_type or not modules_by_type[astro_type]:
        return None
    
    candidates = []
    for mod_id in modules_by_type[astro_type]:
        dist = distance(pad_id, mod_id)
        # Prefer modules we already have a route to
        has_route = route_exists(pad_id, mod_id)
        # Score: lower is better. Existing route gets big bonus (subtract 10000)
        score = dist - (10000 if has_route else 0)
        candidates.append((score, dist, mod_id, has_route))
    
    candidates.sort()
    if candidates:
        return candidates[0][2]  # Return module_id with best score
    return None


# =============================================================================
# INPUT PARSING
# =============================================================================

def parse_turn_input():
    """
    Parse one turn's input from stdin.
    Updates global state and returns:
      - resources: int
      - new_buildings: list of building ids added this turn
    """
    global buildings, routes, pods, building_tube_count, used_pod_ids
    
    resources = int(input())
    
    # --- Travel routes ---
    num_travel_routes = int(input())
    # Clear and rebuild routes from scratch each turn (game gives full state)
    routes.clear()
    building_tube_count.clear()
    
    for _ in range(num_travel_routes):
        parts = input().split()
        b1, b2, capacity = int(parts[0]), int(parts[1]), int(parts[2])
        key = route_key(b1, b2)
        is_tp = (capacity == 0)
        routes[key] = {
            'capacity': capacity,
            'is_teleporter': is_tp
        }
        if not is_tp:
            building_tube_count[b1] += 1
            building_tube_count[b2] += 1
    
    # --- Pods ---
    num_pods = int(input())
    pods.clear()
    used_pod_ids.clear()
    for _ in range(num_pods):
        parts = input().split()
        pod_id = int(parts[0])
        num_stops = int(parts[1])
        path = [int(parts[2 + i]) for i in range(num_stops)]
        pods[pod_id] = {
            'id': pod_id,
            'path': path
        }
        used_pod_ids.add(pod_id)
    
    # --- New buildings ---
    num_new_buildings = int(input())
    new_building_ids = []
    
    for _ in range(num_new_buildings):
        parts = input().split()
        module_type = int(parts[0])
        building_id = int(parts[1])
        x = int(parts[2])
        y = int(parts[3])
        
        new_building_ids.append(building_id)
        
        if module_type == 0:
            # Landing pad
            num_astronauts = int(parts[4])
            astronaut_types = [int(parts[5 + i]) for i in range(num_astronauts)]
            buildings[building_id] = {
                'id': building_id,
                'x': x,
                'y': y,
                'type': 0,
                'is_pad': True,
                'astronauts': astronaut_types
            }
        else:
            # Module
            buildings[building_id] = {
                'id': building_id,
                'x': x,
                'y': y,
                'type': module_type,
                'is_pad': False,
                'astronauts': []
            }
            # Add to modules_by_type index
            if building_id not in modules_by_type[module_type]:
                modules_by_type[module_type].append(building_id)
    
    return resources, new_building_ids


# =============================================================================
# STRATEGY HELPERS
# =============================================================================

def get_route_capacity(pad_id, module_id):
    """Get the current capacity of a tube between two buildings. Returns 0 if no tube."""
    key = route_key(pad_id, module_id)
    if key not in routes:
        return 0
    route = routes[key]
    if route['is_teleporter']:
        return float('inf')  # Teleporter has unlimited capacity
    return route['capacity']


def get_route_info(pad_id, module_id):
    """Get detailed info about a route. Returns None if no route exists."""
    key = route_key(pad_id, module_id)
    if key not in routes:
        return None
    return routes[key]


def upgrade_cost(pad_id, module_id):
    """Cost to upgrade a tube (same as building cost: 10 per km)."""
    return tube_cost(pad_id, module_id)


def count_all_astronauts_needing_route(pad_id, module_id):
    """
    Count total astronauts on a pad that need to go to a specific module.
    This considers all astronaut types that match the module's type.
    """
    pad = buildings.get(pad_id)
    mod = buildings.get(module_id)
    if not pad or not mod or not pad['is_pad']:
        return 0
    
    mod_type = mod['type']
    return sum(1 for t in pad['astronauts'] if t == mod_type)


def calculate_route_demand(pad_id, module_id):
    """
    Calculate a demand score for a route based on astronaut count.
    Higher = more astronauts need this route.
    """
    return count_all_astronauts_needing_route(pad_id, module_id)


def is_route_saturated(pad_id, module_id, max_capacity=3, max_pods=3):
    """
    Check if a route is already "good enough" and doesn't need more investment.
    A route is saturated if:
    - Tube capacity >= max_capacity AND
    - Number of pods serving it >= max_pods
    """
    capacity = get_route_capacity(pad_id, module_id)
    num_pods = get_pods_serving_route(pad_id, module_id)
    return capacity >= max_capacity and num_pods >= max_pods


def get_active_routes():
    """
    Get all (pad_id, module_id) pairs that have an active tube or teleporter.
    Returns list of tuples.
    """
    active = []
    for (a, b), route in routes.items():
        # Check if one is a pad and one is a module
        ba = buildings.get(a)
        bb = buildings.get(b)
        if not ba or not bb:
            continue
        
        if ba['is_pad'] and not bb['is_pad']:
            active.append((a, b))
        elif bb['is_pad'] and not ba['is_pad']:
            active.append((b, a))
    return active


# =============================================================================
# STRATEGY
# =============================================================================

def decide_actions(resources, new_building_ids):
    """
    Improved Strategy with Optimization Layer:
    
    Phase 1 (Basic): Build tubes and initial pods for all (pad, type) pairs
    Phase 2 (Optimize): Use remaining resources to improve busy routes:
      - Upgrade tube capacity on high-demand routes
      - Add more pods to routes that need them
    
    The optimization layer detects "simple" maps (few pads/modules) and invests
    extra resources wisely without over-engineering complex maps.
    """
    global served_routes, used_pod_ids, building_tube_count, planned_tubes_this_turn
    
    actions = []
    remaining_resources = resources
    
    # Reset planned tubes for this turn
    planned_tubes_this_turn = []
    
    # Track tubes we're building THIS turn (for tube count limit)
    tubes_built_this_turn = defaultdict(int)
    
    # Track upgrades done this turn (to avoid double-upgrading)
    upgrades_this_turn = set()
    
    # =========================================================================
    # PHASE 1: Basic network - build tubes and initial pods
    # =========================================================================
    
    # Collect all (pad_id, astro_type, module_id, astro_count) that need service
    needs_service = []
    
    for bid, building in buildings.items():
        if not building['is_pad']:
            continue
        
        # Count astronauts per type on this pad
        type_counts = defaultdict(int)
        for t in building['astronauts']:
            type_counts[t] += 1
        
        for astro_type, count in type_counts.items():
            # Find best module for this type
            module_id = choose_best_module(bid, astro_type)
            if module_id is None:
                continue
            
            needs_service.append({
                'pad_id': bid,
                'module_id': module_id,
                'astro_type': astro_type,
                'astro_count': count
            })
    
    # Sort by astronaut count (descending) - prioritize routes with more astronauts
    needs_service.sort(key=lambda x: -x['astro_count'])
    
    debug(f"Needs service: {len(needs_service)} routes")
    
    # Phase 1a: Build tubes for all needed routes
    for item in needs_service:
        pad_id = item['pad_id']
        module_id = item['module_id']
        
        # Skip if tube already exists
        if route_exists(pad_id, module_id):
            continue
        
        # Check 5-tube limit
        current_pad_tubes = building_tube_count[pad_id] + tubes_built_this_turn[pad_id]
        current_mod_tubes = building_tube_count[module_id] + tubes_built_this_turn[module_id]
        
        if current_pad_tubes >= 5 or current_mod_tubes >= 5:
            debug(f"Tube limit reached for {pad_id} or {module_id}")
            continue
        
        # Check for crossing
        if tube_crosses_existing(pad_id, module_id):
            debug(f"Tube {pad_id}-{module_id} would cross existing tube, skipping")
            continue
        
        # Calculate cost
        cost = tube_cost(pad_id, module_id)
        
        if cost > remaining_resources:
            debug(f"Not enough resources for tube {pad_id}-{module_id} (cost={cost}, have={remaining_resources})")
            continue
        
        # Build the tube
        actions.append(f"TUBE {pad_id} {module_id}")
        remaining_resources -= cost
        tubes_built_this_turn[pad_id] += 1
        tubes_built_this_turn[module_id] += 1
        planned_tubes_this_turn.append((pad_id, module_id))
        debug(f"Building tube {pad_id}-{module_id} (cost={cost})")
    
    # Phase 1b: Create initial pods (at least 1 per route)
    for item in needs_service:
        pad_id = item['pad_id']
        module_id = item['module_id']
        
        route_pair = route_key(pad_id, module_id)
        
        # Check if route exists (either existing or just built)
        tube_exists = route_exists(pad_id, module_id) or (pad_id, module_id) in planned_tubes_this_turn or (module_id, pad_id) in planned_tubes_this_turn
        
        if not tube_exists:
            continue
        
        # Check how many pods already serve this route
        existing_pods = get_pods_serving_route(pad_id, module_id)
        
        # Ensure at least 1 pod per route
        if existing_pods >= 1:
            continue
        
        # Check if we already marked this route as served this session
        if route_pair in served_routes:
            continue
        
        if remaining_resources < 1000:
            continue
        
        pod_id = get_next_pod_id()
        if pod_id is None:
            debug("No more pod IDs available")
            continue
        
        # Create looping pod: pad -> module -> pad
        actions.append(f"POD {pod_id} {pad_id} {module_id} {pad_id}")
        remaining_resources -= 1000
        used_pod_ids.add(pod_id)
        served_routes.add(route_pair)
        debug(f"Created initial pod {pod_id}: {pad_id} -> {module_id} -> {pad_id}")
    
    # =========================================================================
    # PHASE 2: Optimization layer - use remaining resources wisely
    # =========================================================================
    
    # Build list of active routes with their demand
    active_routes = get_active_routes()
    
    # Also include routes we just built this turn
    for (a, b) in planned_tubes_this_turn:
        if (a, b) not in active_routes and (b, a) not in active_routes:
            ba = buildings.get(a)
            bb = buildings.get(b)
            if ba and bb:
                if ba['is_pad']:
                    active_routes.append((a, b))
                else:
                    active_routes.append((b, a))
    
    # Calculate demand for each route and sort by demand (highest first)
    route_demands = []
    for (pad_id, module_id) in active_routes:
        demand = calculate_route_demand(pad_id, module_id)
        capacity = get_route_capacity(pad_id, module_id)
        num_pods = get_pods_serving_route(pad_id, module_id)
        route_demands.append({
            'pad_id': pad_id,
            'module_id': module_id,
            'demand': demand,
            'capacity': capacity,
            'num_pods': num_pods
        })
    
    route_demands.sort(key=lambda x: -x['demand'])
    
    debug(f"Active routes for optimization: {len(route_demands)}")
    for rd in route_demands[:5]:  # Show top 5
        debug(f"  Route {rd['pad_id']}->{rd['module_id']}: demand={rd['demand']}, cap={rd['capacity']}, pods={rd['num_pods']}")
    
    # Optimization loop: keep investing until resources are low or routes are saturated
    # We iterate multiple times to gradually improve all routes
    optimization_rounds = 0
    max_optimization_rounds = 10  # Prevent infinite loops
    
    while remaining_resources >= 1000 and optimization_rounds < max_optimization_rounds:
        optimization_rounds += 1
        made_improvement = False
        
        for rd in route_demands:
            pad_id = rd['pad_id']
            module_id = rd['module_id']
            route_pair = route_key(pad_id, module_id)
            
            # Get current state (may have changed from previous iterations)
            current_capacity = get_route_capacity(pad_id, module_id)
            current_pods = get_pods_serving_route(pad_id, module_id)
            demand = rd['demand']
            
            # Skip if demand is 0
            if demand == 0:
                continue
            
            # Calculate ideal capacity and pods based on demand
            # Rule of thumb: capacity should be ~demand/10 (min 1), pods should be ~demand/5 (min 1)
            ideal_capacity = max(1, (demand + 9) // 10)
            ideal_pods = max(1, (demand + 4) // 5)
            
            # Cap at reasonable maximums to avoid over-investment
            max_capacity = min(ideal_capacity, 4)  # Don't go above capacity 4
            max_pods = min(ideal_pods, 5)  # Don't create more than 5 pods per route
            
            # Strategy: alternate between upgrading capacity and adding pods
            # Upgrade capacity first if it's the bottleneck
            
            # Check if we should upgrade capacity
            if current_capacity < max_capacity and current_capacity > 0:
                # Only upgrade existing tubes (capacity > 0 means it's a tube, not teleporter)
                if route_pair not in upgrades_this_turn:
                    cost = upgrade_cost(pad_id, module_id)
                    if cost <= remaining_resources:
                        actions.append(f"UPGRADE {pad_id} {module_id}")
                        remaining_resources -= cost
                        upgrades_this_turn.add(route_pair)
                        # Update our local tracking (actual routes dict won't update until next turn)
                        rd['capacity'] = current_capacity + 1
                        made_improvement = True
                        debug(f"Upgrading tube {pad_id}-{module_id} (cost={cost}, new_cap={current_capacity + 1})")
                        continue  # Move to next route
            
            # Check if we should add more pods
            if current_pods < max_pods:
                if remaining_resources >= 1000:
                    pod_id = get_next_pod_id()
                    if pod_id is not None:
                        actions.append(f"POD {pod_id} {pad_id} {module_id} {pad_id}")
                        remaining_resources -= 1000
                        used_pod_ids.add(pod_id)
                        rd['num_pods'] = current_pods + 1
                        made_improvement = True
                        debug(f"Adding pod {pod_id} to route {pad_id}-{module_id} (now {current_pods + 1} pods)")
                        continue
        
        # If we didn't improve anything this round, stop
        if not made_improvement:
            debug(f"No more improvements possible, stopping optimization")
            break
    
    debug(f"Optimization complete after {optimization_rounds} rounds, remaining resources: {remaining_resources}")
    
    return actions


# =============================================================================
# MAIN GAME LOOP
# =============================================================================

def main():
    global turn
    
    while True:
        turn += 1
        debug(f"=== TURN {turn} ===")
        
        # Parse input
        resources, new_building_ids = parse_turn_input()
        
        debug(f"Resources: {resources}")
        debug(f"Buildings: {len(buildings)}")
        debug(f"Routes: {len(routes)}")
        debug(f"Pods: {len(pods)}")
        debug(f"New buildings this turn: {new_building_ids}")
        
        # Decide actions
        actions = decide_actions(resources, new_building_ids)
        
        # Output
        if actions:
            print(";".join(actions))
        else:
            print("WAIT")


if __name__ == "__main__":
    main()
