# Architecture — SCHC-Aware TSCH Cell Allocation

> Draft skeleton. To be completed in Phase 1.

## 1. Scope and Assumptions

## 2. System Model
### 2.1 Network Topology
### 2.2 Traffic Model
### 2.3 TSCH Slotframe and Channel Configuration

## 3. Protocol Stack
### 3.1 IEEE 802.15.4 TSCH
### 3.2 6top / 6P
### 3.3 SCHC Compression and Fragmentation Layer
### 3.4 RPL Routing

## 4. Baseline Schedulers
### 4.1 MSF (RFC 9033)
### 4.2 Orchestra

## 5. Proposed SCHC-Aware Scheduling Function
### 5.1 Cross-Layer Interface (SCHC → Scheduler)
### 5.2 Cell Demand Estimation
### 5.3 Cell Placement Strategy
### 5.4 Adaptation and Cell Release

## 6. Contiki-NG Integration
### 6.1 Source Layout (`src/`)
### 6.2 Build Configuration (`project-conf.h`, Makefile)
### 6.3 Dependency Pinning (`third_party/contiki-ng`)

## 7. Experiment Design
### 7.1 Cooja Scenarios (`simulations/`)
### 7.2 Parameters and Repetitions
### 7.3 Metrics Collection (Energy, PDR, Latency, Cell Utilization)
### 7.4 Analysis Pipeline (`analysis/`)

## 8. Threats to Validity

## 9. Open Questions
