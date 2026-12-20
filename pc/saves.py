# SPDX-License-Identifier: GPL-2.0-or-later
"""Preserve KOTOR saves and cached paths when the guest renames files."""
from pathlib import Path
import sys

anchor = '''            this->path = path;
            this->nativePath = nativePath;
            this->name = Fs::getFileNameFromPath(path);'''

def replace(text, old, new):
    if text.count(old) != 1:
        raise RuntimeError(f"Unknown Boxedwine rename implementation near {old[:60]}")
    return text.replace(old, new)


def patch(root):
    source=root/'source/io/fsfilenode.cpp'
    text=source.read_text(encoding='utf-8')
    # The runtime root is LocalState/K1Runtime. Keep rollback ZIPs outside
    # both that Wine profile and the guest game folder. A backup failure must
    # never prevent the game from writing a new save.
    declaration='std::set<BString> FsFileNode::nonExecFileFullPaths;'
    text=replace(text,declaration,r'''#include "../../pc/k1_save_backup.hpp"
static void k1BeforeWrite(const FsFileNode& node) noexcept {
    try {
        const bool automatic = node.path.startsWith("/mnt/drive_k/saves/000001 - AUTOSAVE/", true);
        if (!automatic && !node.path.startsWith("/mnt/drive_k/saves/000000 - QUICKSAVE/", true)) return;
        if (!Fs::rootNode) return;
        const auto state = std::filesystem::path(Fs::rootNode->nativePath.c_str()).parent_path();
        const auto slot = std::filesystem::path(node.nativePath.c_str()).parent_path();
        if (k1save::snapshot(state, slot, automatic))
            klog("KOTOR I: saved previous %s in K1-SaveBackups", automatic ? "autosave" : "quicksave");
    } catch (...) {
        kwarn("KOTOR I: save backup unavailable");
    }
}

''' + declaration)
    text=replace(text,'        result = unlink(nativePath.c_str()) == 0;',
                 '        k1BeforeWrite(*this);\n        result = unlink(nativePath.c_str()) == 0;')
    text=replace(text,'        openFlags|=O_TRUNC;',
                 '        k1BeforeWrite(*this);\n        openFlags|=O_TRUNC;')
    # On Windows a guest may delete a save still open in another handle.
    # Retain the node and original path if neither unlink nor staging succeeds.
    text=replace(text,'''        BString dosAttrib = nativePath + EXT_DOSATTRIB;
        unlink(dosAttrib.c_str());\n''','')
    start=text.index('        S64* tmpPos = new S64[this->openNodes.size()];')
    end=text.index('        this->removeNodeFromParent();',start)
    text=text[:start]+r'''        std::vector<std::pair<FsOpenNode*,S64>> reopen;
        this->openNodes.for_each([&reopen](KListNode<FsOpenNode*>* n) {
            if (n->data->isOpen()) {
                reopen.emplace_back(n->data, n->data->getFilePointer());
                n->data->close();
            }
        });
        BString pending = FsFileNode::getNativeTmpPath();
        result = ::rename(nativePath.c_str(), pending.c_str()) == 0;
        if (result) this->nativePath = pending;
        for (auto& saved : reopen) {
            saved.first->reopen();
            if (saved.first->isOpen()) saved.first->seek(saved.second);
        }
    }
    if (result) {
        if (exists) unlink((originalNative + EXT_DOSATTRIB).c_str());
'''+text[end:]
    head='    bool exists = Fs::doesNativePathExist(this->nativePath);'
    text=replace(text,head,'    const BString originalNative = this->nativePath;\n'+head)
    # Resolve K: to the mounted folder, not its Wine symlink. Creating
    # cached children on the symlink hid saves on a fresh process load.
    before='std::shared_ptr<FsNode> parentNode = Fs::getNodeFromLocalPath(B(""), parentPath, false);'
    text=replace(text,before,'std::shared_ptr<FsNode> parentNode = parent;')
    # Resolve before closing any handles. Aliases can name the same cached
    # node. Removing the destination in that case destroys the source itself.
    parent = '''    std::shared_ptr<FsNode> parent = Fs::getNodeFromLocalPath(B(""), Fs::getParentPath(path), true);
    if (!parent) {
        return -K_ENOENT;
    }

    BString fileName = Fs::getFileNameFromPath(path);'''
    text=replace(text,parent+'\n','')
    pos='    std::vector<S64> tmpPos;'
    text=replace(text,pos,pos+'\n'+parent+r'''
    if (parent->getChildByName(fileName).get() == this) return 0;
    const bool k1Mount = parent->path == "/mnt/drive_k" || parent->path.startsWith("/mnt/drive_k/");
    if (k1Mount) path = parent->path + "/" + fileName;''')
    # Error exits must reach the handle restoration loop at the end.
    text=replace(text,'''                    if (existingNode->isDirectory())
                        return -K_EISDIR;
                    return -K_ENOTDIR;''','''                    result = existingNode->isDirectory() ? -K_EISDIR : -K_ENOTDIR;
                    break;''')
    text=replace(text,'''                    result = existingNode->removeDir();
                    if (result!=0)
                        return result;''','''                    result = existingNode->removeDir();
                    if (result!=0) break;''')
    # A failed save must leave the old file intact. On Windows CRT rename
    # cannot overwrite an existing file, but filesystem::rename can.
    loop='    for (U32 i=0;i<3;i++) {'
    text=replace(text,loop,loop+'\n        std::shared_ptr<FsNode> k1Replace;')
    text=replace(text,'                    existingNode->remove();',r'''                    if (k1Mount && !this->isLink() && !existingNode->isLink()) {
                        k1Replace = existingNode;
                        nativePath = existingNode->nativePath;
                    } else {
                        existingNode->remove();
                    }''')
    move='        result = ::rename(this->nativePath.c_str(), nativePath.c_str());'
    text=replace(text,move,r'''        if (k1Replace) {
            std::error_code ec;
            std::filesystem::rename(this->nativePath.c_str(), nativePath.c_str(), ec);
            if (ec) {
                result = -translateErr(ec.default_error_condition().value());
                KNativeThread::sleep(100);
                continue;
            }
            k1Replace->removeNodeFromParent();
            unlink((nativePath + EXT_DOSATTRIB).c_str());
            result = 0;
        } else {
            result = ::rename(this->nativePath.c_str(), nativePath.c_str());
        }''')
    # Existing files on a mount default to read-only. Wine cannot renew
    # quicksaves after a restart unless it can replace these generated files.
    anchor_mode='    return result;\n}\n\nS32 translateErr(U32 e)'
    text=replace(text,anchor_mode, r"""    const BString& p = this->path;
    if (p == "/mnt/drive_k" || p.compareTo("/mnt/drive_k/swkotor.ini", true) == 0 ||
        p.startsWith("/mnt/drive_k/saves/", true) || p.compareTo("/mnt/drive_k/saves", true) == 0 ||
        p.startsWith("/mnt/drive_k/gameinprogress", true) ||
        p.startsWith("/mnt/drive_k/currentgame", true) ||
        p.startsWith("/mnt/drive_k/futuregame", true) ||
        p.startsWith("/mnt/drive_k/temp", true)) result |= K__S_IWRITE;
""" + anchor_mode)
    source.write_text(replace(text,anchor, r'''            const BString oldLocal = this->path;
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
