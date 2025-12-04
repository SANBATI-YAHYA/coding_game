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
# STRATEGY
# =============================================================================

def decide_actions(resources, new_building_ids):
    """
    Improved Level 0 Strategy:
    - Phase 1: Identify all (pad, type) pairs that need service
    - Phase 2: Build tubes for routes that don't have one (respecting crossings)
    - Phase 3: Create pods for routes that need them (limit based on astronaut count)
    
    Key improvements:
    - Check for tube crossings before building
    - Reuse existing routes/pods when possible
    - Limit pods based on actual astronaut demand
    - Track served routes to avoid duplicate pods
    
    Returns a list of action strings.
    """
    global served_routes, used_pod_ids, building_tube_count, planned_tubes_this_turn
    
    actions = []
    remaining_resources = resources
    
    # Reset planned tubes for this turn
    planned_tubes_this_turn = []
    
    # Track tubes we're building THIS turn (for tube count limit)
    tubes_built_this_turn = defaultdict(int)
    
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
    
    # Phase 1: Build tubes for all needed routes (if affordable and valid)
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
    
    # Phase 2: Create pods for routes that need them
    for item in needs_service:
        pad_id = item['pad_id']
        module_id = item['module_id']
        astro_count = item['astro_count']
        
        route_pair = route_key(pad_id, module_id)
        
        # Check if route exists (either existing or just built)
        tube_exists = route_exists(pad_id, module_id) or (pad_id, module_id) in planned_tubes_this_turn or (module_id, pad_id) in planned_tubes_this_turn
        
        if not tube_exists:
            continue
        
        # Check how many pods already serve this route
        existing_pods = get_pods_serving_route(pad_id, module_id)
        
        # Calculate how many pods we need (roughly 1 pod per 10 astronauts, minimum 1)
        # Each pod can move ~1 astronaut per turn on average with a simple loop
        desired_pods = max(1, (astro_count + 9) // 10)
        
        # Limit to avoid over-spending (max 3 pods per route for now)
        desired_pods = min(desired_pods, 3)
        
        pods_to_create = desired_pods - existing_pods
        
        if pods_to_create <= 0:
            continue
        
        # Check if we already marked this route as served this session
        if route_pair in served_routes and existing_pods > 0:
            continue
        
        # Create pods
        for _ in range(pods_to_create):
            if remaining_resources < 1000:
                break
            
            pod_id = get_next_pod_id()
            if pod_id is None:
                debug("No more pod IDs available")
                break
            
            # Create looping pod: pad -> module -> pad
            actions.append(f"POD {pod_id} {pad_id} {module_id} {pad_id}")
            remaining_resources -= 1000
            used_pod_ids.add(pod_id)
            debug(f"Created pod {pod_id}: {pad_id} -> {module_id} -> {pad_id}")
        
        # Mark this route as served
        served_routes.add(route_pair)
    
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
