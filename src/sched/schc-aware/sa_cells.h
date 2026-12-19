/*
 * Deterministic placement of ephemeral burst cells (platform-independent,
 * unit-tested on the host).
 *
 * The burst slotframe is split into two interleaved slot classes: even and
 * odd timeslots. A directed link (tx -> rx) uses one class only:
 *
 *   slot(j) = 2 * ((H(tx, rx) + j) mod (L / 2)) + class,   j = 0..k-1
 *   ch      = 1 + H(rx) mod num_ch
 *
 * A relay never has RX and TX burst cells in the same timeslot as long as
 * it sends in the class opposite to the one it receives in. The sender picks
 * its class from its hop depth (parity), so classes alternate along every
 * path to the root, and falls back to the other class if its own RX burst
 * cells already occupy the preferred one (stale depth after a topology
 * change). The chosen class is signalled to the next hop with each frame.
 *
 * The channel offset depends on the receiver only, so a receiver can serve
 * two children whose slots coincide with a single RX cell.
 */
#ifndef SA_CELLS_H_
#define SA_CELLS_H_

#include <stdint.h>

#define SA_CLASS_NONE   0xFF
#define SA_DEPTH_NONE   0xFF

struct sa_placement {
  uint16_t base;         /* first timeslot */
  uint16_t ch;           /* channel offset */
};

/* Compute the cells of link tx -> rx; ts must hold k entries. k is clipped to
 * the class size; returns the number of timeslots written. */
uint8_t sa_cells_place(const uint8_t *tx, const uint8_t *rx, uint8_t addr_len,
                       uint8_t slot_class, uint8_t k, uint16_t sf_len, uint8_t num_ch,
                       struct sa_placement *p, uint16_t *ts);

/* Class for a node at the given hop depth. rx_class_mask has bit c set if the
 * node holds RX burst cells of class c. SA_CLASS_NONE: no safe class. */
uint8_t sa_cells_tx_class(uint8_t depth, uint8_t rx_class_mask);

#endif /* SA_CELLS_H_ */
