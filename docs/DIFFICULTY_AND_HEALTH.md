# Difficulty, incoming damage, suit armor, and health regeneration

This note documents the player health, incoming damage scaling, suit armor, and automatic health regeneration
mechanics reverse-engineered from `libDeadSpace.so` (`GameConstants` singleton at `0x22f7b8`, constructor
`0x22cbfc`, size `0x1284`).

## Difficulty enum (`SaveGame::Difficulty`)

`SaveGame::getDifficulty` (`0x1afbcc`) returns an integer enum mapped to save/string identifiers by
`SaveGame::getDifficultyString` (`0x1b0990`):

| Enum value | Save / internal string | UI label | Incoming damage multiplier | Auto health regen |
|---:|---|---|---:|---|
| `-1` | `NONE` | — | — | — |
| `0` | `NORMAL` | Medium | `1.00×` (unscaled fallthrough) | Enabled |
| `1` | `HARD` | Hard | `1.75×` (`GameConstants +0xf4`) | Enabled |
| `2` | `SOFT` | Easy | `0.25×` (`GameConstants +0xf0`) | Enabled |
| `3` | `DIFF_NIGHT` | Nightmare (unexposed in retail menu) | `1.75×` (`GameConstants +0xf4`) | **Disabled** |

Any out-of-range value formats as `UNKNOWN`.

`DIFF_NIGHT` (`"Nightmare"` in `published/stringdata/en-us/deadspace.bin`) is present in the binary and wired into
runtime logic, though not selectable in the retail `LayerDifficulty` menu.

### Other difficulty-dependent callers

Beyond incoming damage and health regeneration, `SaveGame::getDifficulty` (`0x1afbcc`, 22 call sites) is queried by:

- **Store & inventory quantities:** `Item::getInventoryQuantity` (`0x09d658`), `Item::getStoreQuantity` (`0x09d780`).
- **Drops:** `GameObject::pickRandomPickup` (`0x178c30`).
- **Stasis:** `WeaponStasis::getAmmoPerClip` (`0x1fb0b0`), `WeaponStasis::onFire` (`0x1fb7f4`),
  `WeaponStasis::getUpgradeValueAsText` (`0x1fba88`), `WeaponStasis::getStasisLevel` (`0x1fbd2c`),
  `WeaponStasis::onUpdate` (`0x1fbe88`), `GameObjectProjectileStasis::explode` (`0x177e54`).
- **Progression & UI:** `SaveGame::markLevelEnd` (`0x1b4e14`), `TrackingManager::startLevel` (`0x1cf530`),
  `LayerDifficulty`, `LayerMainMenu`, `ProfileButton`.

## Player maximum health

`GameObjectPlayable::getHealthMax` (`0x187a84`) computes maximum HP linearly from the Bench RIG HP upgrade count
stored at `[player + 0x564]` (`player.upgrade_level_health` in saves):

```
max_hp = GameConstants[+0xe0] + float(upgrade_level_health) * GameConstants[+0xe4]
       = 200.0 + float(upgrade_level_health) * 25.0
```

| Bench RIG HP upgrades | Max HP | Effective HP w/ Lv 4 Suit (`0.80×` armor) |
|---:|---:|---:|
| `0` (base) | `200.0` | `250.0` |
| `1` | `225.0` | `281.25` |
| `2` | `250.0` | `312.5` |
| `3` | `275.0` | `343.75` |
| `4` (max) | `300.0` | `375.0` |

*(Adjacent `GameConstants` fields `+0xe8 = 60.0` and `+0xec = 10.0` follow the same pattern for base O2 and O2 per
Bench upgrade.)*

## Incoming damage pipeline (`GameObjectPlayable::onDamageReceived`)

`GameObjectPlayable::onDamageReceived` (`0x197320`) starts with `damage = HitEvent[+0x64]` (`s16`) and applies
multiplicative modifiers in order before subtracting from `[player + 0x25c]` via `GameObjectPlayable::setHealth`:

1. **`"defense"` DLC module** (`0x197390..0x1973c4`, `0x1974c8`): if active, `damage *= GameConstants[+0x10]` (`0.75`).
2. **Suit armor tier** (`0x1973c8..0x1973ec`, `[player + 0x560]` = `upgrade_level_rig`):
   - `upgrade_level_rig >= 3` (`GameConstants +0xd8 = 3`, Level 4 Suit): `damage *= GameConstants[+0xdc]` (`0.80`, −20%).
   - Else if `upgrade_level_rig >= 1` (`GameConstants +0xd0 = 1`, Level 2–3 Suits): `damage *= GameConstants[+0xd4]` (`0.90`, −10%).
   - Else (`0`, Level 1 Suit): `1.00×` (unscaled).
3. **Difficulty multiplier** (`0x197400..0x197420`, `0x19758c..0x1975a8`):
   - `2` (`SOFT` / Easy): `damage *= GameConstants[+0xf0]` (`0.25`).
   - `1` (`HARD` / Hard) or `3` (`DIFF_NIGHT` / Nightmare): `damage *= GameConstants[+0xf4]` (`1.75`).
   - `0` (`NORMAL` / Medium): `1.00×` (unscaled).

Combined effective incoming damage multipliers (without DLC `"defense"`):

| Suit tier (`upgrade_level_rig`) | Easy (`0.25×`) | Medium (`1.00×`) | Hard / Nightmare (`1.75×`) |
|---|---:|---:|---:|
| Level 1 (`0`) — `1.00×` | `0.250×` | `1.000×` | `1.750×` |
| Level 2–3 (`1..2`) — `0.90×` | `0.225×` | `0.900×` | `1.575×` |
| Level 4 (`3`) — `0.80×` | `0.200×` | `0.800×` | `1.400×` |

## Automatic health regeneration (`GameObjectPlayable::updateAutoHealthRefill`)

Dead Space Mobile has no Med Pack pickups (`GameObject::pickRandomPickup` drops ammo, credits, and nodes). Instead,
`GameObjectPlayable::updateAutoHealthRefill(int dt_ms)` (`0x18ef94`) passively refills player health:

1. Accumulates `[player + 0x2d0] += dt_ms`.
2. Queries `SaveGame::getDifficulty()` (`0x18efbc`). If `difficulty == 3` (`DIFF_NIGHT` / Nightmare), returns
   immediately — **auto-regeneration is completely disabled on Nightmare**.
3. Checks that the player is alive and `[player + 0x25c] < getHealthMax()`.
4. Waits until `[player + 0x2d0] > GameConstants[+0xa8]` (`250` ms; reset to `0` on relevant player state transitions
   such as `0x192d64`).
5. Selects the recharge rate (HP/second) from suit tier `[player + 0x560]` (`upgrade_level_rig`):

| Suit tier (`upgrade_level_rig`) | Threshold field | Rate field | Recharge rate (HP/s) | Full `200 HP` / `300 HP` refill |
|---|---|---|---:|---:|
| Level 1–2 (`0..1`) | base | `GameConstants +0xac` | `2.5` | `80.0 s` / `120.0 s` |
| Level 3 (`2`) | `>= +0xb0` (`2`) | `GameConstants +0xb4` | `3.5` (+40%) | `57.1 s` / `85.7 s` |
| Level 4 (`3`) | `>= +0xb8` (`3`) | `GameConstants +0xbc` | `4.5` (+80%) | `44.4 s` / `66.7 s` |

6. Applies `new_hp = cur_hp + (float(dt_ms) / 1000.0f) * rate` (divisor `1000.0f` at `0x18f0a8`) and calls
   `GameObjectPlayable::setHealth(new_hp, /*suppress_audio=*/0)`.

## All health modification and restoration paths (`GameObjectPlayable::setHealth`)

`GameObjectPlayable::setHealth(float hp, bool suppress_audio)` (`0x18edd4`) clamps `hp` to `[0.0, getHealthMax()]`.
When `suppress_audio == 0`, it also compares `old_hp / max_hp` and `new_hp / max_hp` against `0.50` and `0.25`
(`0x18ef7c..0x18ef80`) to trigger low-health and critical-health suit alerts when crossing downward.

There are **9** call sites to `GameObjectPlayable::setHealth` in `libDeadSpace.so`:

| Caller | Address | Effect on player HP | Works on Nightmare? |
|---|---|---|---|
| `GameObjectPlayable::updateAutoHealthRefill` | `0x18f08c` | Passive HP/s refill | No (gated out at `0x18efc0`) |
| `Bench::upgradeWeapon` | `0x08edb4` | Refills HP to full when purchasing a RIG HP node | Yes |
| `GameObjectPlayable::init` | `0x1997c4` | Initializes player to full HP on spawn | Yes |
| `GameObjectPlayable::fromSerialized` | `0x19c408`, `0x19c528` | Calls `setHealth(getHealthMax(), 1)` on level transitions | Yes |
| `GameObjectPlayable::fromSerialized` | `0x19d50c` | Restores saved `player.hp` on checkpoint reload | Preserves damaged HP |
| `GameWorld::restartLevel` | `0x229e74` | Resets player to full HP on level restart | Yes |
| `GameObjectPlayable::onDamageReceived` | `0x197438` | Subtracts scaled hit damage | Yes |
| `GameObjectPlayable::stateTransition` | `0x192f40` | State-driven health update | Yes |

On `DIFF_NIGHT` (Nightmare), each level acts as a single-health-bar run: mid-level checkpoints preserve damaged HP,
while level/tram transitions, level restarts, and Bench RIG HP upgrades are the only health refills.

## Related docs

- [SAVE_FORMAT.md](SAVE_FORMAT.md) — `misc.difficulty`, `player.hp`, `player.upgrade_level_health`, and `player.upgrade_level_rig` save fields.
