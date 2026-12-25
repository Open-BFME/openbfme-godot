"""Inventory the player's object INIs for the W3D contact sheet tool.

This is an offline index of draw declarations. It never executes Lua or selects
states on behalf of the game. Save raw observations and unresolved references
alongside the sample plan so omissions can be inspected.
"""
from __future__ import annotations

import ntpath
import re
from collections import defaultdict
from functools import lru_cache

from w3dlib import RetailBigIndex

_OBJECT = re.compile(r"(?im)^\s*(object|childobject|objectreskin)\s+(\w+)(?:[ \t]+(\w+))?")
_INCLUDE = re.compile(r'(?im)^[ \t]*#include\s+"([^"]+)"')
_FLASH = re.compile(r'CurDrawable(Hide|Show)SubObject\s*\(\s*"([^"]+)"', re.I)
_UNIT = {"INFANTRY", "CAVALRY", "HERO", "MONSTER", "PORTER", "SIEGEENGINE", "MACHINE",
         "DOZER", "WORKER", "ARCHER", "WILD", "CREEP", "ANIMAL"}
_SIDES = {"men": "Men", "rohan": "Rohan", "gondor": "Gondor", "dwarves": "Dwarves",
          "elves": "Elves", "mordor": "Mordor", "isengard": "Isengard", "wild": "Goblins",
          "angmar": "Angmar", "goblins": "Goblins"}
_GROUPS = ("idle", "walk", "attack", "death")


def _scan(text):
    """Collect only the draw, equipment and horde fields used in the audit."""
    row = {"draw": [], "weapon_sets": [], "upgrades": [], "payload": [], "remove": []}
    draw = state = upgrade = weapons = None
    for line in text.splitlines():
        parts = line.strip().split(None, 1)
        if not parts:
            continue
        key, _, value = line.strip().partition("=")
        key = key.strip().lower()
        value = value.strip()
        first = parts[0].lower().rstrip("=")
        if key in ("kindof", "side"):
            row[key] = value
        elif key == "draw":
            tokens = value.split()
            draw = {"module": tokens[0], "tag": tokens[-1], "models": [], "states": []}
            row["draw"].append(draw)
            state = upgrade = weapons = None
        elif key == "removemodule":
            row["remove"].append(value.lower())
        elif key == "behavior":
            draw = state = weapons = None
            upgrade = None
            if value.lower().startswith("subobjectsupgrade"):
                upgrade = {"tag": value.split()[-1]}
                row["upgrades"].append(upgrade)
        elif first == "weaponset":
            weapons = {"weapons": []}
            row["weapon_sets"].append(weapons)
            draw = state = upgrade = None
        elif key == "armorset" or first == "armorset":
            weapons = None
        elif weapons is not None and key == "conditions":
            weapons["conditions"] = value
        elif weapons is not None and key == "weapon":
            weapons["weapons"].append(value)
        elif upgrade is not None and key in ("showsubobjects", "hidesubobjects", "excludesubobjects",
                                               "triggeredby", "upgradetexture"):
            upgrade.setdefault(key, []).append(value)
        elif key == "initialpayload":
            row["payload"].append(value)
        elif draw is not None:
            if first in ("modelconditionstate", "defaultmodelconditionstate", "conditionstate",
                         "animationstate", "idleanimationstate", "transitionstate") or key in (
                             "modelconditionstate", "animationstate", "idleanimationstate", "transitionstate"):
                tag = re.split(r"[=\s]", line.strip(), maxsplit=1)[0].lower()
                cond = line.strip()[len(tag):].lstrip("= \t").upper()
                state = {"type": tag, "conditions": cond, "hide": [], "show": []}
                if "animation" in tag or tag == "transitionstate":
                    state["clips"] = []
                    draw["states"].append(state)
            elif key in ("model", "modelname") and value:
                if not state or "clips" in state:
                    state = {"type": "model", "conditions": "", "hide": [], "show": []}
                draw["models"].append(dict(state, model=value.split()[0].lower()))
            elif key == "animationname" and state is not None and "clips" in state and value:
                state["clips"].append(value.split()[0])
            elif key in ("staticmodellodmode", "skeleton", "skeletonname"):
                draw[key] = value
            elif state is not None:
                for op, name in _FLASH.findall(line):
                    state[op.lower()].append(name.upper())
                if key in ("hidesubobject", "showsubobject"):
                    state[key[:4]].extend(value.upper().split())
    return row


def inventory(idx: RetailBigIndex):
    issues = []
    objects = {}
    defines = {}

    @lru_cache(maxsize=None)
    def expand(path):
        raw = idx.read_path(path)
        if raw is None:
            issues.append("Missing include " + path)
            return ""
        text = re.sub(r"(?m)(?:;|//).*?$", "", raw.decode("latin1"))

        def include(match):
            name = match[1].replace("/", "\\").lower()
            return expand(ntpath.normpath(ntpath.join(ntpath.dirname(path), name)))
        return _INCLUDE.sub(include, text)

    for path in sorted(idx.entries):
        if path.startswith("data\\ini\\") and path.endswith((".ini", ".inc")):
            if not path.startswith("data\\ini\\object\\") or not path.endswith(".ini"):
                data = idx.read_path(path).decode("latin1")
                for key, n in re.findall(r"(?im)^\s*#define\s+(\w+)\s+(\d+)\b", data):
                    defines[key] = int(n)
                continue
            if path.split("\\")[3] in {"obsolete", "demotest", "cinematic"}:
                continue
            text = expand(path)
            matches = list(_OBJECT.finditer(text))
            for i, match in enumerate(matches):
                name = match[2]
                body = text[match.end(): matches[i+1].start() if i+1 < len(matches) else len(text)]
                obj = _scan(body)
                obj.update(name=name, source=path, parent=match[3] if match[1].lower() != "object" else None)
                objects[name.lower()] = obj

    @lru_cache(maxsize=None)
    def resolve(name):
        child = objects[name]
        if not child["parent"]:
            return child
        base = child["parent"].lower()
        if base not in objects:
            issues.append("Missing parent " + base + " for " + name)
            return child
        parent = resolve(base)
        merged = {**parent, **child}
        for field in ("draw", "upgrades"):
            replaced = {m["tag"].lower() for m in child[field]} | set(child["remove"])
            merged[field] = [m for m in parent[field] if m["tag"].lower() not in replaced] + child[field]
        for field in ("payload", "weapon_sets"):
            if not child[field]:
                merged[field] = parent[field]
        return merged

    hordes = defaultdict(dict)
    for name in objects:
        obj = resolve(name)
        if "HORDE" not in obj.get("kindof", "").upper().split():
            continue
        for payload in obj["payload"]:
            if len(payload.split()) < 2:
                continue
            unit, n = payload.split()[:2]
            hordes[unit.lower()][obj["name"]] = int(n) if n.isdigit() else defines.get(n, n)

    units = {}
    for name in objects:
        obj = resolve(name)
        kinds = set(obj.get("kindof", "").upper().split())
        path = obj["source"]
        if kinds & {"STRUCTURE", "HORDE", "PROJECTILE"}:
            continue
        if not (name in hordes or kinds & _UNIT or "\\units\\" in path or "\\createahero\\" in path):
            continue
        obj["hordes"] = hordes.get(name, {})
        obj["faction"] = _SIDES.get(obj.get("side", "").lower(), "Neutral")
        units[obj["name"]] = obj
    return {"objects": units, "issues": sorted(set(issues))}


def _motion(state):
    flags = set(state["conditions"].split())
    if state["type"] == "transitionstate":
        return None
    if "DYING" in flags or "DEATH_1" in flags:
        return "death"
    if any(f.startswith(("FIRING", "PREATTACK", "ATTACKING", "USING_WEAPON")) for f in flags):
        return "attack"
    if "MOVING" in flags:
        return "walk"
    if state["type"] == "idleanimationstate" or not flags or flags <= {
            "MOUNTED", "SELECTED", "WEAPONSET_TOGGLE_1", "WEAPONSET_PLAYER_UPGRADE", "HERO",
            "USER_1", "USER_2", "USER_3", "USER_4", "STANDING_ON_WALL"}:
        return "idle"
    return None


def _plan(obj, draw, model, variant, attack_clip=None):
    active = set(model["conditions"].split())
    active.update(["WEAPONSET_PLAYER_UPGRADE"] if variant == "upgrade" else variant.split())
    candidates = defaultdict(list)
    for state in draw["states"]:
        group = _motion(state)
        if not group and not attack_clip:
            continue
        flags = set(state["conditions"].split())
        if "MOUNTED" in flags and "MOUNTED" not in active:
            continue
        if flags & {"PARALYZED", "STUNNED", "THROWN_PROJECTILE", "SWIMMING", "WORLD_BUILDER"}:
            continue
        score = len(flags-active) - 3 * len(flags & active)
        if group == "idle" and state["type"] == "idleanimationstate":
            score -= 1
        for clip in state["clips"]:
            if clip.lower() != "none":
                slot = group
                if attack_clip:
                    if re.search(attack_clip, clip, re.I):
                        slot = "attack"
                    elif slot in (None, "attack"):
                        continue
                prefer = slot == "attack" and "_ATK" in clip.upper()
                candidates[slot].append((score - int(prefer), clip, state))
    samples = {}
    for group in _GROUPS:
        options = []
        seen = set()
        for _, clip, state in sorted(candidates[group], key=lambda item: item[0]):
            if clip in seen:
                continue
            hidden = set(model["hide"]) - set(model["show"])
            for upgrade in obj["upgrades"]:
                for v in upgrade.get("showsubobjects", []):
                    hidden.update(v.upper().split())
            if variant == "upgrade":
                for upgrade in obj["upgrades"]:
                    for v in upgrade.get("hidesubobjects", []):
                        hidden.update(v.upper().split())
                    for v in upgrade.get("showsubobjects", []):
                        hidden.difference_update(v.upper().split())
            hidden.update(state["hide"])
            hidden.difference_update(state["show"])
            options.append({"clip": clip, "conditions": state["conditions"], "hide": sorted(hidden)})
            seen.add(clip)
        samples[group] = options
    return samples


def shots(roster, *, variants=False, attack_clip=None):
    rows = {}
    ranks = {}
    for name, obj in roster["objects"].items():
        for draw in obj["draw"]:
            switches = {flag for state in draw["states"] + draw["models"]
                        for flag in state["conditions"].split() if flag.startswith("WEAPONSET_TOGGLE_")}
            switched_models = {flag: {m["model"] for m in draw["models"] if flag in m["conditions"].split()}
                               for flag in switches}
            for model in draw["models"]:
                stem = model["model"]
                if stem in {"", "none"} or "WORLD_BUILDER" in model["conditions"]:
                    continue
                opts = [""]
                if variants:
                    if obj["upgrades"]:
                        opts.append("upgrade")
                    opts.extend(sorted(flag for flag, models in switched_models.items()
                                       if not models or stem in models))
                for option in opts:
                    key = stem + ("-" + option.lower() if option else "")
                    pose = _plan(obj, draw, model, option, attack_clip)
                    current = rows.setdefault(key, {"objects": [], "poses": {}, "model": stem, "id": key})
                    if name not in current["objects"]:
                        current["objects"].append(name)
                    # A riderless horse and a knight use the same skin. A
                    # disguised hero can also point at an unrelated skeleton.
                    desired = "WEAPONSET_PLAYER_UPGRADE" if option == "upgrade" else option
                    flags = set(model["conditions"].split()) - {"NONE"}
                    rank = (sum(bool(s) for s in pose.values()), bool(obj["hordes"]),
                            obj["faction"] != "Neutral", "riderless" not in name.lower(),
                            "dead" not in name.lower(), desired in flags, -len(flags), not obj["parent"])
                    if key not in ranks or rank > ranks[key]:
                        ranks[key] = rank
                        current.update(poses=pose, faction=obj["faction"], conditions=model["conditions"],
                                       tag=draw["tag"], source=name, variant=option)
    return rows
