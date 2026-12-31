"""Inventory the building draws in the mounted edition, including child objects.

Model names alone aren't a reliable classifier. A lair can use a rock, an
upgrade can be its own animation, a fortress has several independent draws,
and the same door leaf occurs under more than one condition. Keep those uses
for auditing even when several of them select the same W3D.
"""
from __future__ import annotations

import csv
from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path
import re

from w3dlib import RetailBigIndex

SIDES = {
    "men": "Men", "gondor": "Men", "rohan": "Men", "arnor": "Arnor",
    "elven": "Elves", "elves": "Elves", "ents": "Elves", "dwarven": "Dwarves",
    "dwarves": "Dwarves", "angmar": "Angmar", "mordor": "Mordor", "evilmen": "Mordor",
    "isengard": "Isengard", "wild": "Goblins",
}
OBJECT = re.compile(r"(?im)^\s*(object|childobject|objectreskin)\s+([^\s]+)[ \t]*([^\n]*)")
FIELD = re.compile(r"(?im)^\s*(\w+)\s*=[ \t]*([^\n]*)")
SWITCH = re.compile(r'(?im)(?:\bhidesubobjects?\s*=\s*([^\n]+)|'
                    r'CurDrawableHideSubObject(?:Permanently)?\s*\(\s*"([^"]+))')
DRAW = re.compile(r"(?im)^\s*draw\s*=\s*(\w+)[ \t]+(\w+)")
STATE = re.compile(r"(?im)^\s*(?:(defaultmodelconditionstate)\b|"
                   r"(modelconditionstate|model|modelname|floormodel|aliasconditionstate)\s*=[ \t]*([^\n]*))")


@dataclass(frozen=True)
class Use:
    template: str
    faction: str
    draw: str
    state: str
    model: str
    lod: int
    switches: frozenset[str]
    reason: str = ""
    clips: tuple[str, ...] = ()
    night: tuple[str, ...] = ()


def _objects(index):
    records = {}
    for path in sorted(index.entries):
        if not path.startswith("data\\ini\\object\\") or not path.endswith(".ini"):
            continue
        if any(part in path.split("\\") for part in ("obsolete", "demotest", "cinematic")):
            continue
        text = re.sub(r"(?:;|//).*", "", index.read_path(path).decode("latin1"))
        starts = list(OBJECT.finditer(text))
        for i, match in enumerate(starts):
            end = starts[i + 1].start() if i + 1 < len(starts) else len(text)
            kind, name, base = match.groups()
            parent = base.split()[0].lower() if base.strip() and kind.lower() != "object" else ""
            records[name.lower()] = name, parent, path, text[match.end():end]
    return records


def _draws(body):
    matches = list(DRAW.finditer(body))
    for i, match in enumerate(matches):
        end = matches[i + 1].start() if i + 1 < len(matches) else len(body)
        text = body[match.end():end]
        state = "DEFAULT"
        models = []
        for default, key, value in STATE.findall(text):
            value = " ".join(value.upper().split())
            if default:
                state = "DEFAULT"
            elif key.lower() == "modelconditionstate":
                state = value or "DEFAULT"
            elif key.lower() == "aliasconditionstate":
                if models:
                    models.append((value, models[-1][1]))
            elif value:
                models.append((state, value.split()[0].lower()))
        clips = tuple(dict.fromkeys(s.lower() for s in re.findall(
            r"(?im)^\s*animationname\s*=\s*([\w.]+)", text)))
        yield match[2].lower(), (match[1].lower(), models, clips)


def _reason(kind, module, state, model):
    if "EXPANSION_PAD" in kind or "REBUILD_HOLE" in kind or "CAPTUREFLAG" in kind:
        return "plot, hole or flag"
    if module == "w3dfloordraw":
        return "ground decal"
    if state == "WORLD_BUILDER":
        return "editor"
    if not model or model == "none":
        return "no model"
    if re.search(r"_(?:d3|rubble|de)$", model) or any(
            flag in state.split() for flag in ("RUBBLE", "POST_RUBBLE", "POST_COLLAPSE", "COLLAPSING")):
        return "collapse or rubble"
    if re.search(r"(?:_r$|rubble|_d4$|_ud3$)", model):
        return "ruin"
    if re.search(r"^(?:..hc|dwarf(?:_|$)|mbtheeye|mbmdoom)|(?:flag|foundation|lava|guy_skn|forgesu_skn|boil_skn|cauld_skn)", model):
        return "colour banner, plot, crew or effect"
    if re.match(r"(?:dubarrl|wufiredrk|iuwarg|iu_bomb|multntcl|crebain|bats_|fx|ex|nbasepin|wbfoundation)", model):
        return "crew, effect or marker"
    return ""


def inventory(index: RetailBigIndex):
    records = _objects(index)
    paths = {path.rsplit("\\", 1)[-1][:-4] for path in index.all_w3d_paths()}
    for name, parent, path, body in records.values():
        lineage = [body]
        seen = set()
        while parent in records and parent not in seen:
            seen.add(parent)
            _, parent, _, text = records[parent]
            lineage.insert(0, text)
        fields, modules, switches = {}, {}, set()
        for text in lineage:
            fields.update((key.lower(), value.strip().lower()) for key, value in FIELD.findall(text))
            for tag in re.findall(r"(?im)^\s*(?:removemodule|replacemodule)\s+(\w+)", text):
                modules.pop(tag.lower(), None)
            modules.update(_draws(text))
            for a, b in SWITCH.findall(text):
                switches.update(word.lower().split(".")[-1] for word in (a or b).split())
        kind = fields.get("kindof", "").upper().split()
        parts = path.split("\\")
        if "structures" in parts:
            faction = SIDES.get(parts[-2], "Neutral")
        elif "STRUCTURE" in kind and parts[3] == "neutral":
            faction = "Neutral"
        elif "STRUCTURE" in kind and parts[3] in ("civilian", "goodfaction", "evilfaction"):
            faction = "Civilian" if parts[3] == "civilian" else SIDES.get(fields.get("side"), "Neutral")
        else:
            continue
        # BuildingBehavior owns the window mask. It can follow the last
        # draw or sit between draws, and applies to all the object's models.
        night = tuple(fields.get("nightwindowname", "").split())
        found = False
        for tag, (module, models, clips) in modules.items():
            for state, model in models:
                if model == "none":
                    continue
                found = True
                reason = _reason(kind, module, state, model)
                if (faction == "Civilian" and parts[-1] != "rohanbuildings.ini"
                        and not {"LINKED_TO_FLAG", "CAPTURABLE"}.intersection(kind)):
                    reason = "scenery outside playable roster"
                for level, suffix in enumerate(("", "m", "l")):
                    stem = model + suffix
                    if level and stem not in paths:
                        continue
                    decision = reason
                    if stem not in paths and reason in ("", "collapse or rubble"):
                        decision = "missing retail model"
                    yield Use(name, faction, tag, state, stem, level, frozenset(switches),
                              decision, clips, night)
        if not found:
            yield Use(name, faction, "", "", "", 0, frozenset(), "no model")


def roster(uses):
    uses = tuple(uses)
    # A single W3D replacement applies to *all* of its states. Avoid a
    # surviving decoration if the damaged file doubles as terminal rubble.
    models = defaultdict(list)
    terminal = {u.model for u in uses if u.reason == "collapse or rubble"}
    # A dedicated collapse skin can carry trim down with its rigid pieces.
    # No static, shared or post-collapse use is allowed. The patcher must
    # still prove that the geometry ends below ground on the installed clip.
    collapsing = {u.model for u in uses if u.model in terminal and re.search(r"_d3[ml]?$", u.model)}
    for u in uses:
        if (u.reason != "collapse or rubble" or not u.clips
                or not {"RUBBLE", "DYING", "COLLAPSING"}.intersection(u.state.split())):
            collapsing.discard(u.model)
    for use in uses:
        if (not use.reason and use.model not in terminal) or use.model in collapsing:
            models[use.model].append(use)
    return models


def write_inventory(filename: Path, uses, results):
    filename.parent.mkdir(parents=True, exist_ok=True)
    terminal = {u.model for u in uses if u.reason == "collapse or rubble"}
    with filename.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream)
        writer.writerow(("faction", "object", "draw", "state", "model", "lod", "action", "retail_tris",
                         "added_tris", "night_windows", "draw_clips", "hide_patterns"))
        for use in sorted(uses, key=lambda u: (u.faction, u.template, u.draw, u.model, u.state)):
            reason = use.reason or ("shared with collapse" if use.model in terminal else "unbuilt")
            action, before, added = results.get(use.model, (reason, "", ""))
            writer.writerow((use.faction, use.template, use.draw, use.state, use.model, use.lod,
                             action, before, added, " ".join(use.night), " ".join(use.clips),
                             " ".join(sorted(use.switches))))
