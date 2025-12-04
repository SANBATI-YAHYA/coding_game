# ODC Champions 2025 - Selenia City Bot Development

## Current Status
- [x] Step 1: Skeleton with parsing + WAIT
- [ ] Step 2: Level 0 strategy (connect pads to nearest matching module)
- [ ] Step 3: Handle capacity/upgrades
- [ ] Step 4: Teleporters
- [ ] Step 5: Advanced balancing

## Data Structures
- `buildings[id]` - all buildings with coords, type, astronaut info
- `routes[(a,b)]` - tubes (capacity>0) and teleporters (capacity=0)
- `pods[id]` - pod paths
- `building_tube_count[id]` - for 5-tube limit
- `processed_pads` - pads we've already connected

## Key Constraints
- Max 5 tubes per building
- Tubes cannot cross other tubes
- Tube cost = 10 * distance (Euclidean)
- Pod cost = 1000
- Teleporter cost = 5000

## Test Cases Progress
- [ ] Example 1
- [ ] Example 2
- [ ] Example 3
- [ ] Example 4
- [ ] Example 5
- [ ] Example 6
- [ ] Example 7
- [ ] Example 8
- [ ] Example 9
- [ ] Example 10
- [ ] Example 11
- [ ] Example 12
