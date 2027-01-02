"""Add a wallpaper to Discover without releasing a new version of the app.

    python add-wallpaper.py video.mp4 "Name" "One short sentence about it."

Needs ffmpeg and the GitHub command line (gh), signed in. It uploads the video, then adds the picture and
the entry to docs/wallpapers. Nobody sees the wallpaper until you commit and push that folder.
Only use videos you made or have the right to share.
"""
import hashlib, json, pathlib, re, shutil, subprocess, sys, tempfile

if len(sys.argv) != 4:
    sys.exit(__doc__)
video, name, description = pathlib.Path(sys.argv[1]), sys.argv[2].strip(), sys.argv[3].strip()
if video.suffix.lower() != ".mp4" or not video.is_file():
    sys.exit(f"Not an .mp4 file: {video}")
wid = re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-")
root = pathlib.Path(__file__).resolve().parent
folder = root / "docs" / "wallpapers"
listing = folder / "list.json"
items = json.loads(listing.read_text("utf-8"))
if not wid or any(i["id"] == wid for i in items) or (root / "wallpapers" / f"{wid}.mp4").exists():
    sys.exit(f'"{name}" is already used. Pick another name.')

gh = lambda *a, **k: subprocess.run(["gh", *a], cwd=root, **k)
subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(video), "-frames:v", "1", "-vf", "scale=960:-2", "-q:v", "3", str(folder / f"{wid}.jpg")], check=True)
if gh("release", "view", "wallpapers", capture_output=True).returncode:
    # A pre-release that isn't "latest": the app's Update button and the website only look at the latest release.
    gh("release", "create", "wallpapers", "--prerelease", "--latest=false", "--title", "Wallpapers",
       "--notes", "Videos for the Discover page in Stillframe. To get the app, use the latest release instead.", check=True)
with tempfile.TemporaryDirectory() as tmp:
    copy = shutil.copy(video, pathlib.Path(tmp) / f"{wid}.mp4")
    gh("release", "upload", "wallpapers", str(copy), check=True)   # refuses to replace an existing file

items.insert(0, {"id": wid, "name": name, "description": description, "sha256": hashlib.sha256(video.read_bytes()).hexdigest()})
listing.write_text(json.dumps(items, indent=2, ensure_ascii=False) + "\n", "utf-8")
print(f"Uploaded. To show it in everyone's app:\n  git add docs/wallpapers\n  git commit -m \"New wallpaper: {name}\"\n  git push")
