#!/usr/bin/env python3
"""Make a long dummy novel in Markdown for testing Nova.

    python3 tools/mkbook.py [words] [output]

Writes Mac Roman text with CR line endings, as Nova itself saves.
The prose is made up from word lists, so it reads like a story at a glance
but says nothing; it is seeded, so every run gives the same book.
"""
import random
import sys

WORDS = int(sys.argv[1]) if len(sys.argv) > 1 else 100_000
OUT = sys.argv[2] if len(sys.argv) > 2 else "Long Test.md"

rnd = random.Random(1987)

names = ["Mara", "Tobias", "Elin", "Hugo", "Ada", "Rook", "Sefa", "Ivo", "Wren", "Corin"]
places = ["the harbour", "the old mill", "the lighthouse", "the market square",
          "the station", "the orchard", "the ferry landing", "the chapel", "the boatyard"]
things = ["lantern", "letter", "key", "map", "coat", "compass", "photograph",
          "ledger", "knife", "bell", "rope", "kettle", "ticket", "ring"]
adjs = ["grey", "quiet", "cold", "narrow", "broken", "distant", "heavy", "pale",
        "familiar", "crooked", "salt-stained", "half-open", "unfinished", "careful"]
verbs_past = ["walked", "waited", "listened", "turned", "paused", "laughed", "shivered",
              "hesitated", "looked back", "kept going", "sat down", "stood still"]
weather = ["The rain came sideways off the water.", "Fog had settled over the roofs.",
           "The wind worried at the shutters.", "A thin sun broke through the cloud.",
           "Snow had begun, slow and certain.", "The tide was turning somewhere below."]
said = ["said", "asked", "whispered", "replied", "muttered", "called"]
lines = ["We should have left an hour ago", "I don't think it was ever locked",
         "Tell me what you saw", "It was here yesterday", "You knew, didn't you",
         "Nobody comes this way any more", "Keep your voice down",
         "I'm not sure that matters now", "Where did you find it",
         "There isn't time to explain", "Just this once", "Then we wait"]

def cap(s):
    return s[0].upper() + s[1:]

def emph(word):
    r = rnd.random()
    if r < 0.03:
        return "*" + word + "*"
    if r < 0.04:
        return "**" + word + "**"
    if r < 0.043:
        return "~~" + word + "~~"
    return word

def narration():
    n, p, t, a = rnd.choice(names), rnd.choice(places), rnd.choice(things), rnd.choice(adjs)
    forms = [
        f"{n} {rnd.choice(verbs_past)} near {p}, holding the {a} {t} as if it might {rnd.choice(['vanish', 'break', 'speak', 'burn'])}.",
        f"The {t} was {a}, and older than anyone in {p} would admit.",
        f"By the time {n} reached {p}, the light had gone {a} and thin.",
        f"Nobody had mentioned the {t}—not once, not even {n}.",
        f"{n} counted the steps twice, then a third time, and still the {t} was missing.",
        f"It was the kind of {a} evening that made {p} feel smaller than it was.",
        f"Somewhere behind them a door closed, and {n} {rnd.choice(verbs_past)}.",
        f"There had been a {t} on the table this morning… there was not one now.",
        rnd.choice(weather),
    ]
    s = rnd.choice(forms)
    return " ".join(emph(w) if w.isalpha() and len(w) > 3 else w for w in s.split(" "))

def dialogue():
    n = rnd.choice(names)
    line = rnd.choice(lines)
    end = "?" if line.startswith(("Where", "Tell", "You knew")) and rnd.random() < 0.7 else "."
    if end == "?":
        return f"“{line}?” {n} {rnd.choice(said)}."
    return f"“{line},” {n} {rnd.choice(said)}. “{cap(rnd.choice(lines))}.”"

def paragraph():
    k = rnd.randint(2, 7)
    return " ".join(dialogue() if rnd.random() < 0.3 else narration() for _ in range(k))

def letter():
    n = rnd.choice(names)
    body = [f"> Dear {rnd.choice(names)},", ">"]
    for _ in range(rnd.randint(2, 4)):
        body.append("> " + narration())
    body += [">", f"> Yours, {n}"]
    return "\n".join(body)

def checklist():
    return "\n".join(f"- the {rnd.choice(adjs)} {rnd.choice(things)}" for _ in range(rnd.randint(3, 5)))

titles = ["The Harbour", "Low Tide", "A Key Without a Door", "What the Ferry Carried",
          "Salt", "The Lighthouse Keeper", "Second Thoughts", "Under the Mill",
          "The Ledger", "Nightwatch", "Small Hours", "The Long Way Round", "Ashore",
          "The Bell", "Crossing", "Unfinished Business", "The Orchard in Winter",
          "Lantern Light", "A Ticket North", "Fog", "The Chapel Steps", "Return",
          "Undertow", "Paper and Ink", "The Boatyard", "Signals", "Driftwood",
          "Half-Open Doors", "Still Water", "The Map", "Weathering", "Old Debts",
          "The Coat", "Breakwater", "Before the Storm", "The Storm", "After",
          "Mooring", "The Last Ferry", "Landfall"]

out, count = [], 0
def emit(block):
    global count
    out.append(block)
    count += len(block.split())

chapters = len(titles)
per_chapter = WORDS // (chapters + 2)

for ci, title in enumerate(["Prologue"] + titles + ["Epilogue"]):
    emit("# " + title)
    target = count + (per_chapter // 3 if title in ("Prologue", "Epilogue") else per_chapter)
    scene_at = [target - per_chapter * f // 3 for f in (2, 1)] if title not in ("Prologue", "Epilogue") else []
    while count < target:
        if scene_at and count >= scene_at[0]:
            emit("***")
            scene_at.pop(0)
        r = rnd.random()
        if r < 0.01:
            emit(letter())
        elif r < 0.015:
            emit(narration() + " " + rnd.choice(names) + " made a list:")
            emit(checklist())
        else:
            emit(paragraph())

text = ("\n\n".join(out) + "\n").replace("'", "\u2019")
data = text.replace("\n", "\r").encode("mac_roman")
with open(OUT, "wb") as f:
    f.write(data)
print(f"{OUT}: {count} words, {len(data)} bytes, {chapters + 2} chapters")
