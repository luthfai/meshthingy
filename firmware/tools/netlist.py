"""Print every net of the meshthingy schematic as `net: REF.pin(function), ...`.

    kicad-cli sch export netlist --format kicadsexpr -o /tmp/mesh.net ../meshthingy.kicad_sch
    python3 -I tools/netlist.py /tmp/mesh.net | grep -E 'U6\\.|IO17'
"""
import re
import sys

text = open(sys.argv[1]).read()
body = text[text.index("(nets"):]
tokens = re.findall(r'\(|\)|"(?:[^"\\]|\\.)*"|[^\s()]+', body)


def parse(i):
    out = []
    while i < len(tokens):
        t = tokens[i]
        if t == "(":
            sub, i = parse(i + 1)
            out.append(sub)
        elif t == ")":
            return out, i + 1
        else:
            out.append(t.strip('"'))
            i += 1
    return out, i


tree, _ = parse(1)  # ["nets", [net ...], ...]
for net in tree[1:]:
    if not isinstance(net, list) or net[0] != "net":
        continue
    name = next(x[1] for x in net if isinstance(x, list) and x[0] == "name")
    nodes = []
    for n in net:
        if isinstance(n, list) and n[0] == "node":
            d = {x[0]: x[1] for x in n[1:] if isinstance(x, list)}
            nodes.append(f"{d['ref']}.{d['pin']}" + (f"({d['pinfunction']})" if "pinfunction" in d else ""))
    print(f"{name}: {', '.join(nodes)}")
