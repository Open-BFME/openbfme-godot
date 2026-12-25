> **Superseded on 2026-12-22 by [`docs/COMMANDER-V2-SPEC.md`](../COMMANDER-V2-SPEC.md).** The neural (PPO) design below was stopped after an independent review: its trained micro did not measurably beat one scripted attack-move, and its reward counted wounded hordes as healthy. Kept for the record.

# Commander v2 (`OBFMAI02`) — Rock-Solid Engineering Specification

**Branch / Worktree:** `feat/commander-v2` (`<worktree>`, branched from `Open-BFME/openbfme-godot` `main` @ `d707a70c`)  
**Retail Data (local):** `BFME2_INSTALL=<install>/BFME2`, `ROTWK_INSTALL=<install>/RotWK`  
**Goal:** One universal, lockstep-deterministic, fog-of-war-fair neural skirmish AI (~570 KB total, <1 ms CPU/tick) that plays **all factions, all maps, 1v1/2v2/FFA, and mods**, crushes retail Brutal (>90% win rate, >1.4 army cost-trade ratio), and trains in **days, not months**.

---

## 1. Non-Negotiable Invariants

1. **Zero Cheating (`AIFair`):** Every observation read and every target/power query runs inside an `AIFair::Scope(player)`. The AI sees only:
   - Its own and allied objects.
   - Currently visible, unstealthed enemy objects (`ShroudManager::clientObjectStatus` is `CLEAR` or `PARTIAL_CLEAR`).
   - Scouted enemy structures (`ShroudManager::hasSeen`) + its own deterministic fog-memory grid of last-seen enemy armies with age decay.
   - Frame-0 start positions (lobby info).
   - Zero resource/build-time/cost bonuses and zero `Upgrade_*AIMultiPlayer`.
2. **Bit-Exact Lockstep Determinism:**
   - **Zero floating-point ops in neural inference.** Every weight, bias, activation, pooling op, Conv2D, dot-product, and Hard-GRU state update uses exact fixed-point integer math (`int16` Q12, `int32` Q24, `int64` accumulators).
   - Model checksum (FNV-1a over all file bytes) + Brain 2's 64-dim `int16` Hard-GRU hidden state + fog-memory grid join `StateHasher`.
   - Any missing, corrupted, or schema-mismatched `.obfmai` fails loudly — never silently falls back to retail AI.
3. **Retail AI Isolation:** Easy / Normal / Hard / Brutal retail AI paths and state hashes remain 100% unchanged.
4. **Human-Like Action Rate:**
   - Brain 1 (Micro): every **3 logic frames (0.6 s)** per active combat squad (max 1 order/squad/0.6s; effective APM logged and capped below 200 APM).
   - Brain 2 (Macro): every **10 logic frames (2.0 s)** per commander player.

---

## 2. Exact Fixed-Point Integer Math Specification (C++ & PyTorch QAT Parity)

All neural operations in C++ and PyTorch QAT forward passes MUST match **bit-for-bit**:

- **Fixed-Point Scale:** `Q = 12` (`ONE = 4096`).
- **Input Normalization:**
  ```cpp
  int16_t norm_q12(int32_t raw, int32_t scale) {
      int64_t v = (static_cast<int64_t>(raw) * 4096) / (scale > 0 ? scale : 1); // truncating toward zero
      return static_cast<int16_t>(std::clamp<int64_t>(v, -32767, 32767));
  }
  ```
- **Arithmetic Shift Helper (identical on all compilers/architectures):**
  ```cpp
  inline int64_t rshift_floor(int64_t x, int shift) {
      return x >> shift; // C++20/two's-complement arithmetic floor shift; verified by unit test
  }
  inline int16_t clamp_q12(int64_t x) {
      return static_cast<int16_t>(std::clamp<int64_t>(x, -32767, 32767));
  }
  ```
- **Linear Layer (`int16` weights Q12 `[out][in]`, `int32` bias Q24 `[out]`):**
  ```cpp
  int64_t acc = bias[j];
  for (int i = 0; i < in; ++i) acc += static_cast<int64_t>(w[j * in + i]) * x[i];
  int16_t y = clamp_q12(rshift_floor(acc, 12));
  ```
- **ReLU:** `y = (y > 0) ? y : 0;`
- **Masked Mean-Pool over `N` valid entities (`N >= 1`):**
  ```cpp
  // sum in int64, truncating division by N (0 if N == 0)
  mean[d] = (N > 0) ? clamp_q12(sum[d] / N) : 0;
  ```
- **Masked Max-Pool over `N` valid entities:** `max[d]` over valid entities (`0` if `N == 0`).
- **2D Convolution (`3×3`, stride 2, padding 1, zero-pad):** exact same `int64` MAC + `bias[c_out]` + `rshift_floor(acc, 12)` + `clamp_q12` + ReLU.
- **Integer Hard-GRU (`h` in Q12 `[-4096, 4096]`, zero floats, zero `exp()`):**
  - `hard_sigmoid_q12(x) = clamp(rshift_floor(x + 2048, 1), 0, 4096)` (maps `[-2048, 6144]` → `[0, 4096]`, i.e., `[-0.5, 1.5]` → `[0, 1]`).
  - `hard_tanh_q12(x) = clamp(x, -4096, 4096)` (maps `[-1, 1]`).
  - Given input `x` and previous `h`:
    ```cpp
    z = hard_sigmoid_q12(linear_z(x, h));                  // update gate in [0, 4096]
    r = hard_sigmoid_q12(linear_r(x, h));                  // reset gate in [0, 4096]
    rh = clamp_q12(rshift_floor((int64_t)r * h, 12));
    n = hard_tanh_q12(linear_n(x, rh));                    // candidate state in [-4096, 4096]
    h_new = clamp_q12(rshift_floor((int64_t)(4096 - z) * n + (int64_t)z * h, 12));
    ```
- **Pointer Dot-Product Scoring (`q`, `k_i` in Q12, dim `D=32`):**
  ```cpp
  int64_t acc = 0;
  for (int d = 0; d < 32; ++d) acc += (int64_t)q[d] * k_i[d];
  int32_t logit_i = static_cast<int32_t>(rshift_floor(acc, 12));
  ```
- **PyTorch QAT Rule:** During training, weights are stored in `float32`, quantized on the fly to `int16` Q12 (`round(w * 4096).clamp(-32767, 32767)`) via Straight-Through Estimator (STE), and the forward pass executes the **exact integer recurrence and shifts** above. **Stage 0 Gate:** Python quantized forward pass and C++ `OBFMAI02` forward pass MUST agree with **0-bit error** across 100 random multi-step rollouts.

---

## 3. Brain 1 — Universal Tactical Micro Net (`~65K params`, `~130 KB`)

### 3.1 Safety Floor vs Neural Ownership
- **Keep C++ `AICompetence` Rules 1, 2 & 4** as unit-level safety floor (within a squad's attack-move, units automatically prefer targets they damage well via `effectPercent`, and never waste arrows on stone walls when units are in range).
- **Brain 1 owns squad-level micro** (replaces rigid Rule 3 fallback/kiting heuristics): target focus, flanking, kiting, holding/screening, retreating, stance-dancing, and hero/unit active abilities.

### 3.2 Exact Observation Schema (`schema_micro_v1`)
Evaluated per active squad (a Horde container, Hero, Monster, or Siege unit). All coordinates are rotated into the **squad-to-mission-target frame** (or squad-to-nearest-enemy frame if idle) so micro is 100% rotation-invariant.

**A. Self Squad (`18` int32 features):**
| # | Feature | Scale | Meaning |
|---:|---|---:|---|
| 0 | `health_pm` | 1000 | `healthPermille(self)` (`0..1000`) |
| 1 | `living_ratio_pm` | 1000 | Living horde members / max members (`1000` for single units) |
| 2 | `build_cost` | 1000 | Effective replacement value |
| 3 | `speed` | 100 | Current locomotor speed |
| 4 | `weapon_range` | 400 | Primary weapon range (0 for pure melee) |
| 5 | `is_ranged` | 1 | 1 if ranged (`range >= 150`), else 0 |
| 6 | `is_hero` | 1 | 1 if `KINDOF_HERO` |
| 7 | `is_siege` | 1 | 1 if `KINDOF_SIEGEENGINE` / `SIEGEWEAPON` |
| 8 | `is_cavalry` | 1 | 1 if `KINDOF_CAVALRY` / crusher |
| 9 | `crush_level` | 4 | Unit's `CrusherLevel` (`0..4`) |
| 10 | `crush_revenge_level` | 4 | Unit's `CrushableLevel` / pike anti-cav flag |
| 11 | `current_stance` | 2 | `0=aggressive, 1=battle, 2=defensive` |
| 12 | `ability_ready` | 1 | 1 if an active combat ability/power is off cooldown |
| 13 | `dist_own_base` | 2000 | Distance to nearest friendly Fortress / base |
| 14 | `in_combat` | 1 | 1 if attacked or took damage in last 10 frames |
| 15 | `recent_dmg_pm` | 500 | Health lost in last 10 frames (per mille) |
| 16 | `mission_type` | 4 | From Brain 2: `0=push, 1=raid_econ, 2=defend, 3=harass_kite, 4=stall` |
| 17 | `dist_mission` | 1500 | Distance to Brain 2's mission target cell center |

**B. Enemy Set (`K_e = 6` nearest visible enemy squads/structures within radius 900, `14` dims each, zero-padded with validity mask):**
1. `rel_dx` (scale 600), 2. `rel_dy` (scale 600), 3. `dist` (scale 900), 4. `health_pm` (1000), 5. `build_cost` (1000), 6. **`effect_self_to_enemy`** (`effectPercent(self, enemy)`, scale 150), 7. **`effect_enemy_to_self`** (`effectPercent(enemy, self)`, scale 150), 8. `crush_threat` (`enemy.crushLevel > self.crushableLevel`, 1), 9. `is_hero` (1), 10. `is_ranged` (1), 11. `is_structure` (1), 12. `is_economy` (1), 13. `targeting_me` (1), 14. `speed_diff` (`enemy.speed - self.speed`, scale 50).

**C. Ally Set (`K_a = 4` nearest friendly squads within radius 700, `8` dims each, zero-padded with validity mask):**
1. `rel_dx` (scale 600), 2. `rel_dy` (scale 600), 3. `health_pm` (1000), 4. `build_cost` (1000), 5. `is_ranged` (1), 6. `is_hero` (1), 7. `in_combat` (1), 8. `dist_diff_to_enemy` (scale 400 — negative means ally is in front screening).

### 3.3 Brain 1 Network Topology (`~64.8K params`)
- `SelfEnc`: `18 → 48` (ReLU)
- `EnemyEnc` (shared across 6 slots): `14 → 48 → 48` (ReLU) → masked `max_pool(48) || mean_pool(48)` = `96`
- `AllyEnc` (shared across 4 slots): `8 → 32 → 32` (ReLU) → masked `max_pool(32) || mean_pool(32)` = `64`
- `Trunk`: `208 → 128 → 128` (ReLU)
- **Heads (from `128`-dim trunk):**
  - `order_head`: `128 → 12` logits (`attack_enemy[0..5]`, `flank_left`, `flank_right`, `kite_back`, `hold_ground`, `advance_mission`, `retreat_base`). Slots without a valid enemy are masked to `-inf`.
  - `stance_head`: `128 → 3` logits (`aggressive`, `battle`, `defensive`).
  - `ability_head`: `128 → 2` logits (`none`, `activate_ability`). Masked to `none` if `ability_ready == 0`.
  - *(Training only, stripped at export)* `value_head`: `128 → 1`.

### 3.4 Exact Order Execution Geometry
- `attack_enemy[k]`: issue `aiAttackObject(enemy[k])` (for cavalry vs crushable infantry, `aiMoveToPosition` *through* enemy center by +90 units to execute real trample!).
- `flank_left` / `flank_right`: move perpendicular ±65° around nearest enemy centroid at radius `max(160, range)` toward enemy backline.
- `kite_back`: move away from nearest threatening enemy by `180` units (ranged units alternate `attack` and `kite_back` across 0.6s ticks naturally!).
- `hold_ground`: `aiGuardPosition(self.pos)` (stops suicidal chasing).
- `advance_mission`: `aiAttackMoveToPosition(mission_target_pos)`.
- `retreat_base`: `aiMoveToPosition(own_base_pos)` (ignoring enemies en route to preserve wounded horde/hero).

---

## 4. Stage 1 Micro Arena Specification (The 100× Speedup)

A dedicated headless mode in `openbfme_ai_arena --micro-arena`:
- Loads retail world **once** (~4.5s), then resets an open/terrain skirmish patch in **<5 ms** per episode!
- **Episode length:** `150` logic frames (**30 game seconds**, = `50` micro decision ticks per squad). Ends early when one side is wiped or retreats to base.
- **Randomized Scenario Generator (every episode samples):**
  1. **Factions:** uniform random pair across all 6 BFME2/RotWK factions (Men, Mordor, Elves, Dwarves, Isengard, Goblins, + Angmar).
  2. **Army Composition:** 2 to 6 squads per side — mixed infantry, archers, pikes, cavalry, siege, and 0–2 heroes (with randomized upgrades: Forged Blades / Heavy Armor / Fire Arrows / Banner Carrier in 35% of episodes).
  3. **Starting Geometry & Asymmetry:** 70% roughly balanced cost (±15%), 30% outnumbered/advantageous (0.6× to 1.5× cost) so Brain 1 learns *when to retreat* as well as *how to fight*.
  4. **Mission Conditioning:** randomizes `(mission_type, target_pos)` — including a mock enemy/ally farm in 25% of episodes so `raid_econ` and `defend` missions are learned directly in Stage 1!
- **Dense Per-Tick Reward (zero-sum value-trade + mission objective):**
  $$r_t = \frac{\Delta \text{EnemyCostDamaged}_t - 1.15 \cdot \Delta \text{OwnCostLost}_t}{\text{InitialArmyCost}} + w_{\text{mission}} \cdot r_{\text{mission}, t} + r_{\text{terminal}}$$
  - The `1.15×` loss penalty explicitly teaches **positive army preservation** (kills the v1 0.30 trade ratio habit).
  - `r_mission` rewards farm damage during `raid_econ`, keeping allied farm alive during `defend`, and advancing toward target during `push` (preventing cowardice/infinite kiting).
  - Opponent in Stage 1: 40% `AICompetence` scripted combat, 60% **self-play** against Brain 1 snapshots (so it learns to beat *both* retail/scripted micro and smart flanking/kiting!).

---

## 5. Brain 2 — Universal Strategic Macro / Zone Net (`~220K params`, `~440 KB`)

Built and trained in **Stage 2** once Brain 1 passes its Stage 1 gate (`>1.40` trade ratio).

### 5.1 Observation Schema (`schema_macro_v1`, every 10 frames / 2.0s)
1. **Global Scalar Vector (`48` dims):** cash, income/min, CP used, CP max, PP available, game frame, tech tier, 6 own army role values, 6 remembered-enemy army role values, 10s/30s value killed & lost, own/known-enemy farm count, production building count, idle/total builders, active production queue depth, hero count, ready spellbook power count, fortress HP/upgrades.
2. **Spatial Tactical Grid (`8×8 × 10` channels, fog-masked):**
   - Ch 0: own total army value, Ch 1: own anti-cav/pike + ranged ratio, Ch 2: own cavalry/raid value, Ch 3: own siege/hero value, Ch 4: own farms/econ, Ch 5: own production/fortress, Ch 6: **last-seen enemy army value**, Ch 7: **enemy memory age (`0..255`, +1/tick when unviewed)**, Ch 8: known enemy farms/econ, Ch 9: known enemy production/fortress.
   - Encoded by 2-layer int16 CNN (`10 → 24 → 32`, `3×3` stride 2 → `2×2×32 = 128` dims).
   - Trained with **8× dihedral symmetry augmentation** (random 90° rotations + flips) so it generalizes to any map and 1v1/2v2/FFA.
3. **Recurrent State (`64`-dim Integer Hard-GRU):** updated every 2.0s tick, hashed into `StateHasher`.

### 5.2 Universal Dynamic Action Heads
1. **Dynamic Production / Tech / Hero / Spellbook Buy (Pointer Head):**
   - Brain 2 outputs `q` (`32` dims).
   - Engine enumerates all *currently legal* buildable/purchasable templates (units, buildings, upgrades, heroes, PP sciences) and encodes each with a `16`-dim attribute vector (`cost`, `build_time`, `cp_cost`, `is_econ`, `is_prod`, `is_upgrade`, `is_hero`, `is_power`, `role_onehot[6]`, `already_owned_count`, `queue_count`) via shared `CandidateEnc` (`16 → 32 → 32`) → `k_i`.
   - Picks `argmax(q · k_i)` alongside a learned `SAVE_CASH` vector. Works on every faction and mod with zero hardcoded IDs.
2. **Base Placement Posture (3 options):** `safe_backline` / `greedy_expand` / `forward_production` → biases `AIPositionSampler::chooseFarmSite` & building placement.
3. **Front Missions (3 army groups: Main, Raid, Reserve):**
   - Each group gets `(mission_type ∈ {push, raid_econ, defend, harass_kite, regroup}, target_cell ∈ 0..63)`.
   - Handed directly into Brain 1 as its mission conditioning!
4. **Spellbook Cast:** `hold` OR `(ready_power_idx, target_cell ∈ 0..63)` → exact pixel snapped inside that cell via `AICompetence::areaPoints`.

---

## 6. Actor-Learner PPO Training Pipeline

```text
[CPU Workers: Local PC (12-16 cores) + Optional VPS]
  openbfme_ai_arena --rollout --logic-only
    └─ streams binary trajectory chunks (obs, h_in, action, mask, logprob, reward, done)
    └─ hot-reloads updated OBFMAI02 weights (~130-570 KB) every N updates
          │
          ▼  (TCP / SSH tunnel)
[GPU Learner: Colab T4/L4 (~1-2 CUs/hr) or Local GPU]
  PyTorch Clipped PPO + GAE + Exact Integer QAT (STE) + Chunked BPTT
    └─ checkpoints every 25 updates to persistent disk / Drive
    └─ runs automated 0-bit C++ parity check before promoting to PFSP league
```

- **PPO Hyperparameters (baseline):** clip `ε = 0.2`, `γ = 0.99` (Micro: `0.97`), `λ = 0.95`, entropy coeff `0.01 → 0.002` cosine decay, AdamW `lr = 3e-4`, value loss coeff `0.5`, grad clip `0.5`, 4 PPO epochs per batch, chunked BPTT `L = 32` for Brain 2 Hard-GRU.
- **PFSP Self-Play League (Stage 3):** 20% retail Brutal anchor + 30% past snapshots (prioritized by `(1 - win_rate)^2`) + 50% current champion / exploiter agents.

---

## 7. File Map & Phased Delivery Plan

### Stage 0 — Foundation & Bit-Exact Parity (No GPU needed)
- `engine/src/GameLogic/SkirmishAI/AIFair.h/.cpp` — clean fog-of-war `AIFair::Scope` & `knows()` on current `main`.
- `engine/src/GameLogic/SkirmishAI/AICompetence.h/.cpp` — clean `effectPercent`, `healthPermille`, `areaPoints` safety floor.
- `engine/src/GameLogic/SkirmishAI/OBFMAI02.h/.cpp` — exact Q12 integer ops (Linear, ReLU, SetPool, Conv2D, Hard-GRU, PointerDot) + `.obfmai` v2 binary loader/saver + FNV-1a checksum.
- `tools/ai_v2/qat_ops.py` — PyTorch QAT STE mirror of `OBFMAI02`.
- `engine/tests/test_obfmai02_parity.cpp` — **Gate 0:** 0-bit diff Python↔C++ across 100 random trajectories + lockstep hash verification.

### Stage 1 — Micro Arena & Brain 1 Training (6–12 hours on CPU+T4/L4)
- `tools/ai_v2/micro_arena.cpp` — persistent headless 30s skirmish simulator (`--rollout` binary protocol + `--eval`).
- `tools/ai_v2/train_micro_ppo.py` — async CPU-actor + GPU-learner PPO trainer for Brain 1.
- **Gate 1:** Brain 1 achieves **>1.40 army cost-trade ratio** against scripted combat across all 6 factions.

### Stage 2 — Macro Hooks & Brain 2 Ladder (1–2 days)
- `engine/src/GameLogic/SkirmishAI/AICommanderV2.h/.cpp` — Brain 2 `8×8` fog-memory grid, dynamic candidate encoder, front-mission handoff to Brain 1, and `StateHasher` integration.
- `tools/ai_v2/full_arena.cpp` + `tools/ai_v2/train_macro_ppo.py` — full `--logic-only` match rollout workers + Hard-GRU PPO learner.
- **Gate 2:** **≥85% win rate vs retail Brutal** across all 6 factions & 4+ maps (fair view, zero cheats) + **>1.20 trade ratio**.

### Stage 3 — PFSP League Self-Play & Ship (2–4 days)
- `tools/ai_v2/league.py` — PFSP opponent pool, ELO/winrate matrix, exploiter agents, difficulty tiers (Easy→Grandmaster).
- **Gate 3:** **≥60% vs Stage 2 champion**, **≥90% vs Brutal**, zero desyncs on Windows+Linux lockstep test, shipped as `godot/data/ai/commander-v2.obfmai`.
