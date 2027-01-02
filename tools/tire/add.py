"""add.py REPOSITORY FOLDER : puts FOLDER/<id>.png into each model of a model repository and lists it in apviz.json.

The files that go to the car stay as they are, so that nobody has to load a model again.
"""
import hashlib, json, shutil, sys
from pathlib import Path

repo, pictures = Path(sys.argv[1]), Path(sys.argv[2])
path = repo / "apviz.json"
before = path.read_text()
j = json.loads(before)
for m in j["models"]:
    source = pictures / (m["id"] + ".png")
    head = source.read_bytes()
    assert head[:8] == b"\x89PNG\r\n\x1a\n" and head[16:26] == bytes([0, 0, 2, 88, 0, 0, 1, 244, 8, 6]), source
    name = m["root"].rsplit("/", 1)[0] + "/preview/tire.png"
    shutil.copyfile(source, repo / name)
    entry = {"path": name, "size": len(head), "sha256": hashlib.sha256(head).hexdigest()}
    m["preview"]["tire"] = {"day": entry, "night": entry}
style = {"indent": 1} if before.startswith("{\n \"") else {"indent": 2}
path.write_text(json.dumps(j, ensure_ascii=False, **style) + ("\n" if before.endswith("\n") else ""))
