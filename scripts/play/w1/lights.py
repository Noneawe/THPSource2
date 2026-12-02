"""Weather W1 step 4: type 500 (light record) nodes per level, from the TRG of each level; positions and reach when --nodes gives them.
python scripts/play/w1/lights.py"""
import json
import subprocess
FILES = ["SKHAN", "SKSL2", "SKMAR", "SKNY", "SKVEN", "SKSS", "SKPH", "SKBUL", "SKB1", "SKHVN", "SKJAM", "SKVANS", "SKWARE"]
for n, f in enumerate(FILES):
    out = subprocess.run([".tools/venv/bin/tony", "assets", "inspect-trg", "--nodes", f"build/assets/all-pkr/files/data/{f}_T.TRG"], capture_output=True, text=True).stdout
    j = json.loads(out)
    types = {t["type"]: (t["name"], t["count"]) for t in j["node_types"]}
    print(f"L{n:<2} {f:7} nodes {j['node_count']:5}  types 490..520:", {t: v for t, v in sorted(types.items()) if 490 <= t <= 520}, "| named light/glow/lamp:", {t: v for t, v in types.items() if any(w in v[0].lower() for w in ("light", "glow", "lamp"))})
