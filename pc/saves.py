# SPDX-License-Identifier: GPL-2.0-or-later
"""Fix cached paths on directory rename in the Boxedwine host."""
from pathlib import Path
import sys

anchor = '''            this->path = path;
            this->nativePath = nativePath;
            this->name = Fs::getFileNameFromPath(path);'''

def patch(root):
    source=root/'source/io/fsfilenode.cpp'
    text=source.read_text(encoding='utf-8')
    if text.count(anchor)!=1:
        raise RuntimeError("Unknown rename implementation")
    # Resolve K: to the mounted folder, not its Wine symlink. Creating
    # cached children on the symlink hid saves on a fresh process load.
    before='std::shared_ptr<FsNode> parentNode = Fs::getNodeFromLocalPath(B(""), parentPath, false);'
    assert text.count(before)==1
    text=text.replace(before,'std::shared_ptr<FsNode> parentNode = parent;')
    source.write_text(text.replace(anchor, r'''            const BString oldLocal = this->path;
            const BString oldNative = this->nativePath;
''' + anchor + r'''
            // KOTOR extracts a save under futuregame and renames it to
            // gameinprogress. The cached descendants must follow the directory
            // or later opens still point to the removed staging directory.
            if (this->isDirectory() && oldNative.length()) {
                std::vector<std::shared_ptr<FsNode>> nodes;
                this->getAllChildren(nodes);
                for (size_t j=0; j<nodes.size(); ++j) {
                    auto child = nodes[j];
                    if (!child || !child->path.startsWith(oldLocal + "/")) continue;
                    child->path = path + child->path.substr(oldLocal.length());
                    if (!child->nativePath.startsWith(oldNative)) continue;
                    child->nativePath = nativePath + child->nativePath.substr(oldNative.length());
                    if (child->isDirectory() && !child->isLink()) child->getAllChildren(nodes);
                }
            }'''),encoding='utf-8')

if __name__=='__main__':
    patch(Path(sys.argv[1]))
