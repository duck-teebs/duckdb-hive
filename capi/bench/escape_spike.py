# Writes Hive-escaped partition directories (FileUtils.escapePathName rules) and prints value/dirname pairs as CSV
import os, sys, json
ESC = set(chr(c) for c in range(1, 0x20)) | set('"#%\'*/:=?\\\x7f{[]^')
def hive_escape(v):
    return ''.join('%%%02X' % ord(c) if c in ESC else c for c in v)
vals = ["a b", "a/b", "a:b", "a=b", "a%b", "a#b", "a?b", "a'b", 'a"b', "a*b", "a\\b", "a{b", "a[b", "a]b", "a^b",
        "é", "a+b", "a,b", "a&b", "a;b", "a\tb", "%41", "a|b", "a<b", "a~b", "a.b"]
root = sys.argv[1]
os.makedirs(root, exist_ok=True)
out = []
for i, v in enumerate(vals):
    d = os.path.join(root, "k=" + hive_escape(v))
    os.makedirs(d, exist_ok=True)
    out.append({"i": i, "value": v, "hive_dir": "k=" + hive_escape(v)})
json.dump(out, open(os.path.join(os.path.dirname(root), "escape_cases.json"), "w"), ensure_ascii=False)
