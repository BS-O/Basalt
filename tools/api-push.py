#!/usr/bin/env python3
"""Push local commits to GitHub through the REST API, bypassing git transport.

`git push` over HTTPS to github.com has been timing out on this network while
the API itself answers normally. This walks the commits between the remote's
current main and local HEAD and replays them through the contents/trees API.

It is a fallback, not a replacement: it only handles plain file
add/modify/delete (no merges, no submodules) and writes a single commit whose
message and author come from the local commit range.
"""
import base64
import json
import os
import subprocess
import sys
import urllib.error
import urllib.request

REPO = "BS-O/Basalt"
BRANCH = "main"

TOKEN = os.environ.get("GITHUB_TOKEN") or subprocess.run(
    ["powershell", "-NoProfile", "-Command",
     "[Environment]::GetEnvironmentVariable('GITHUB_TOKEN','Machine')"],
    capture_output=True, text=True).stdout.strip()
if not TOKEN:
    sys.exit("GITHUB_TOKEN not available")


def api(method, path, body=None):
    url = "https://api.github.com" + path
    data = json.dumps(body).encode("utf-8") if body is not None else None
    req = urllib.request.Request(url, data=data, method=method)
    req.add_header("Authorization", "Bearer " + TOKEN)
    req.add_header("User-Agent", "basalt-sync")
    req.add_header("Accept", "application/vnd.github+json")
    if data:
        req.add_header("Content-Type", "application/json")
    try:
        with urllib.request.urlopen(req, timeout=90) as r:
            payload = r.read()
            return json.loads(payload) if payload else None
    except urllib.error.HTTPError as e:
        detail = e.read().decode("utf-8", "replace")
        sys.exit(f"{method} {path} -> {e.code}\n{detail[:500]}")


def git(*args):
    return subprocess.run(["git"] + list(args), capture_output=True,
                          text=True, check=True).stdout.strip()


# ---- what changed between the remote main and local HEAD ----
remote = api("GET", f"/repos/{REPO}/git/ref/heads/{BRANCH}")
base = remote["object"]["sha"]
head = git("rev-parse", "HEAD")

if base == head:
    print("already up to date")
    sys.exit(0)

# The local commit and the remote one may have no common ancestor: this script
# squashes a range into a single commit, so after one API push the local history
# is no longer a descendant of the remote. Compare the *trees* instead, which
# works regardless of history.
remote_tree = api("GET", f"/repos/{REPO}/git/trees/{base}?recursive=1")
remote_files = {}
for entry in remote_tree.get("tree", []):
    if entry["type"] == "blob":
        remote_files[entry["path"]] = entry["sha"]

local_files = {}
for path in git("ls-files").splitlines():
    local_files[path] = None            # hash computed below as needed

added, deleted = [], []
for path in local_files:
    if path not in remote_files:
        added.append(path)

# A file present remotely but absent locally must be deleted. Anything differing
# in content is rewritten; git hash-object gives us a comparable blob id.
for path, sha in remote_files.items():
    if path not in local_files:
        deleted.append(path)

changed = []
for path in local_files:
    if path in remote_files:
        if path in deleted or path in added:
            continue
        local_sha = git("hash-object", path)
        if local_sha != remote_files[path]:
            changed.append(path)

added = added + changed

print(f"base={base[:7]} head={head[:7]}")
print(f"{len(added)} file(s) to write, {len(deleted)} to delete")

# ---- create blobs ----
tree_entries = []
for path in added:
    data = open(path, "rb").read()
    blob = api("POST", f"/repos/{REPO}/git/blobs",
               {"content": base64.b64encode(data).decode("ascii"),
                "encoding": "base64"})
    tree_entries.append({"path": path, "mode": "100644",
                         "type": "blob", "sha": blob["sha"]})
    print(f"  blob {path} ({len(data)} bytes)")

for path in deleted:
    tree_entries.append({"path": path, "mode": "100644",
                         "type": "blob", "sha": None})
    print(f"  delete {path}")

if not tree_entries:
    print("nothing to do")
    sys.exit(0)

# ---- build the tree on top of the base commit's tree ----
base_commit = api("GET", f"/repos/{REPO}/git/commits/{base}")
tree = api("POST", f"/repos/{REPO}/git/trees",
           {"base_tree": base_commit["tree"]["sha"], "tree": tree_entries})

# ---- commit ----
log = git("log", "--format=%an%x00%ae%x00%s%x00%b", "-1", head).split("\x00")
author_name, author_email, subject, body = (log + ["", "", "", ""])[:4]
message = subject + ("\n\n" + body if body.strip() else "")

commit = api("POST", f"/repos/{REPO}/git/commits",
             {"message": message, "tree": tree["sha"], "parents": [base],
              "author": {"name": author_name, "email": author_email}})
print(f"commit {commit['sha'][:7]}")

api("PATCH", f"/repos/{REPO}/git/refs/heads/{BRANCH}",
    {"sha": commit["sha"], "force": False})
print(f"updated {BRANCH} -> {commit['sha'][:7]}")
