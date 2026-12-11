# Esegue build/replace_versions.py prendendo i numeri di versione da casa/versione.json
# invece che dal buildserver di UrBackup, che li conosce solo per i rami ufficiali.
import json, sys
sys.path.insert(0, "build")
src = open("build/replace_versions.py").read()
old = "version = get_version(get_branch())"
assert old in src
src = src.replace(old, 'version = json.load(open("casa/versione.json"))')
exec(compile(src, "build/replace_versions.py", "exec"), {"__name__": "__main__"})
