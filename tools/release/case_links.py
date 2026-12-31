"""Makes the Windows SDK usable on a file system that knows upper and lower case: adds a link for
each file name as the SDK's own headers write it, and one in lower case."""
import os
import re
import sys

win = sys.argv[1]
roots = [os.path.join(win, "Include", d) for d in ("ucrt", "um", "shared", "winrt")] + [os.path.join(win, "crt")]
libs = [os.path.join(win, "lib", d) for d in ("um", "ucrt", "vc")]
real, wanted = {}, set()
for root in roots + libs:
    for folder, _, files in os.walk(root):
        for name in files:
            path = os.path.join(folder, name)
            if os.path.islink(path):
                continue
            real[(root, os.path.relpath(path, root).lower())] = path
            low = os.path.join(folder, name.lower())
            if not os.path.lexists(low):
                os.symlink(name, low)
            if root in roots:
                with open(path, "rb") as f:
                    for m in re.findall(rb'^\s*#\s*include\s*[<"]([^>"]+)[>"]', f.read(), re.M):
                        wanted.add(m.decode("latin1").replace("\\", "/"))
for name in wanted:
    for root in roots:
        target, link = real.get((root, name.lower())), os.path.join(root, name)
        if target and ".." not in name and not os.path.lexists(link) and os.path.isdir(os.path.dirname(link)):
            os.symlink(os.path.abspath(target), link)
