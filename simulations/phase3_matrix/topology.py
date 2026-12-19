"""Deterministic multi-hop topologies for the Phase 3 matrix.

Nodes are placed at constant density in a square whose side grows with the
network size. The root sits at the middle of the left edge. Every new node
lands within RELIABLE_M of an already placed node, so the network is always
connected over good links. The same (size, seed) pair yields the same
topology for every scheduler and traffic profile, which makes runs paired.
"""
import math
import random

TX_RANGE_M = 50.0
INTERFERENCE_RANGE_M = 100.0
AREA_PER_NODE_M2 = 1300.0
RELIABLE_M = 40.0
MIN_DIST_M = 15.0


def generate(n_nodes, seed):
    rng = random.Random(f"topology-{n_nodes}-{seed}")
    side = math.sqrt(AREA_PER_NODE_M2 * n_nodes)
    nodes = [(0.0, side / 2)]
    while len(nodes) < n_nodes:
        c = (rng.uniform(0, side), rng.uniform(0, side))
        d = [math.dist(c, p) for p in nodes]
        if MIN_DIST_M <= min(d) <= RELIABLE_M:
            nodes.append(c)
    return [(round(x, 2), round(y, 2)) for x, y in nodes]


def hop_depths(nodes, radius=TX_RANGE_M):
    """Minimum hop count to node 0 over links not longer than radius."""
    depth = {0: 0}
    frontier = [0]
    while frontier:
        nxt = []
        for i in frontier:
            for j in range(len(nodes)):
                if j not in depth and math.dist(nodes[i], nodes[j]) <= radius:
                    depth[j] = depth[i] + 1
                    nxt.append(j)
        frontier = nxt
    return [depth[i] for i in range(len(nodes))]
