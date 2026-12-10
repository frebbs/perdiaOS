#!/usr/bin/env python3
"""tools/fsck_pfs.py: check a pfs file system in a disk image, and repair what can be repaired safely.

Job: what e2fsck does for ext2, for the perdia file system (docs/PFS.md, "Checking: fsck"). It trusts nothing it
reads: every block pointer is checked before it is followed. It works in passes, each using what the one before
learned:
  0. the superblock: magic number, version, sizes, and the areas' places worked out again from the sizes; a
     superblock that fails here stops the check (exit 8): nothing after it could be found;
  1. every inode: its type; its block pointers (inside the data area, no block claimed twice); the blocks past its
     size; the count of blocks it holds; a directory's size a whole number of blocks;
  2. the directory tree, from the root: every directory block's entries fit it; "." and ".." come first and point
     at the directory and its parent; every entry names an inode in use, with the right type; no directory is
     reached twice (a loop, or a second hard link to a directory);
  3. inodes in use that no directory names: deleted ones (link count 0) are freed, the others put in /lost+found
     as "#<inode>";
  4. each inode's link count against the entries that name it;
  5. the block and inode bitmaps against what the inodes use, and the superblock's free counts.

Without --repair nothing is written (the image is opened read-only). With --repair each problem that has a fix is
fixed, and the superblock is marked clean with the time of the check. Three of the fixes choose, as e2fsck does:
  - a block claimed by two files stays with the first (the lower inode number) and the other gets a copy of it;
  - a hole in a directory is filled with a new block holding no entries (in the first block, only "." and "..");
  - a directory whose first entries are not "." and ".." gets them written over its first 16 bytes; the entries
    they overwrite are lost with their names, and their inodes, now in no directory, go to /lost+found in pass 3.
A copy of the superblock is kept in the partition's last block (docs/PFS.md, "The superblock's copy"): it is checked
against the superblock, a repair writes it again, and --superblock reads the file system through it when block 1 is
damaged (a repair then writes block 1 again too).

Exit status, as e2fsck's: 0 no problems; 1 problems found and all fixed; 4 problems left; 8 the file system could
not be checked.

Usage: fsck_pfs.py IMAGE [--partition N] [--repair] [--superblock]
(--partition 0: the whole image, a floppy with no MBR)
"""

import argparse
import collections
import pathlib
import stat as st
import sys
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import pfs  # noqa: E402

EXIT_CLEAN, EXIT_FIXED, EXIT_LEFT, EXIT_UNUSABLE = 0, 1, 4, 8
SUPERBLOCK = pfs.SUPERBLOCK_BLOCK
MESSAGES_PER_KIND = 10                  # bitmap differences listed one by one before "... and N more"
KINDS = {kind: name for name, kind in (("regular file", st.S_IFREG), ("directory", st.S_IFDIR),
                                        ("symbolic link", st.S_IFLNK), ("character device", st.S_IFCHR),
                                        ("block device", st.S_IFBLK), ("FIFO", st.S_IFIFO), ("socket", st.S_IFSOCK))}


class Checker:
    def __init__(self, image, repair):
        self.image, self.sb, self.repair = image, image.sb, repair
        self.found = self.fixed = 0
        self.dups = []                  # (inode, file block index or None, holder, block, role) of each doubly held block
        self.map_ready = False          # image.block_map holds what the inodes use, for handing out new blocks
        self.inodes = {}                # inode number -> Inode, for every inode in use
        self.data = {}                  # inode number -> {file block index: block}
        self.claimed = {}               # block -> the inode that holds it
        self.named = collections.Counter()  # inode number -> directory entries naming it
        self.parent_of = {}             # directory inode -> the directory it was reached from
        self.path_of = {pfs.ROOT_INO: "/"}

    def problem(self, text, fix=None):
        """Report a problem; with --repair, run fix (a function) when there is one. Returns True when fixed."""
        self.found += 1
        if self.repair and fix is not None and fix() is not False:   # a fix that cannot be done returns False
            print(f"{text}: fixed")
            self.fixed += 1
            return True
        print(text + (": not fixed" if self.repair else ""))
        return False

    def ready_map(self):
        """Make image.block_map the bitmap of what the inodes use, once, so that new blocks are taken from free ones."""
        if not self.map_ready:
            self.image.block_map = self.expected_blocks()
            self.map_ready = True

    def spare_block(self):
        """A free block for a copy, or None."""
        self.ready_map()
        try:
            return self.image.alloc_block()
        except pfs.FsError:
            print("no free block left")
            return None

    def name(self, ino):
        return f"inode {ino}" + (f" ({self.path_of[ino]})" if ino in self.path_of else "")

    def write_inode(self, ino):
        self.image.write_inode(ino, self.inodes[ino])

    # --- pass 1 ----------------------------------------------------------------------------------------------------

    def pass_inodes(self):
        table = self.image.read_area(self.sb.inode_table, self.sb.inode_table_blocks)
        for ino in range(1, self.sb.inodes + 1):
            at = (ino - 1) * pfs.INODE_SIZE
            if not any(table[at:at + pfs.INODE_SIZE]):
                continue
            inode = pfs.Inode.from_bytes(table[at:at + pfs.INODE_SIZE])
            if inode.mode == 0:
                continue
            if inode.kind not in KINDS:
                self.problem(f"inode {ino}: unknown type in mode {inode.mode:06o}",
                             lambda ino=ino: self.image.write_inode(ino, pfs.Inode()))
                continue
            self.inodes[ino] = inode
            self.check_blocks(ino, inode)

    def check_blocks(self, ino, inode):
        changed = False
        if inode.is_symlink() and not 0 < inode.size <= pfs.SYMLINK_MAX:
            self.problem(f"inode {ino}: symbolic link of {inode.size} bytes")
        in_file = pfs.ceil_div(inode.size, pfs.BLOCK)
        data, held = {}, 0
        for role, index, block, holder in self.image.walk(inode):
            if not self.image.valid_block(block):
                changed |= self.problem(f"inode {ino}: {role} block pointer {block} outside the data area",
                                        lambda h=holder: self.image.clear_pointer(inode, h))
                continue
            if role == "data" and index >= in_file:
                changed |= self.problem(f"inode {ino}: block {block} at file block {index}, past its size "
                                        f"{inode.size}", lambda h=holder: self.image.clear_pointer(inode, h))
                continue
            if block in self.claimed:
                self.dups.append((ino, index, holder, block, role))
            self.claimed.setdefault(block, ino)
            held += 1
            if role == "data":
                data[index] = block
        if inode.blocks != held:
            def fix():
                inode.blocks = held
            changed |= self.problem(f"inode {ino}: holds {held} blocks, its count says {inode.blocks}", fix)
        if inode.is_dir() and inode.size % pfs.BLOCK:
            def fix():
                inode.size -= inode.size % pfs.BLOCK
            changed |= self.problem(f"inode {ino}: directory size {inode.size} is not a whole number of blocks", fix)
        self.data[ino] = data
        if changed:
            self.write_inode(ino)

    def pass_duplicates(self):
        """Each block held a second time (found in pass 1) is copied for the holder that came later. A table block
        (indirect) is copied too, and the pointers in the copy are then the ones fixed: the original is the first
        holder's and must stay as it is."""
        copies = {}                     # (inode, table block) -> the copy of it that inode now holds
        shared = {(ino, block) for ino, _, _, block, role in self.dups if role != "data"}
        for ino, index, holder, block, role in self.dups:
            text = f"block {block} is claimed by inode {self.claimed[block]} and inode {ino}"
            if holder[0] == "block":
                if (ino, holder[1]) in copies:
                    holder = ("block", copies[(ino, holder[1])], holder[2])
                elif (ino, holder[1]) in shared:
                    self.problem(text + " (in a table that could not be copied)")
                    continue

            def copy(ino=ino, index=index, holder=holder, block=block, role=role):
                new = self.spare_block()
                if new is None:
                    return False
                self.image.write_block(new, self.image.read_block(block))
                self.image.set_pointer(self.inodes[ino], holder, new)
                if holder[0] == "inode":
                    self.write_inode(ino)
                if role == "data":
                    self.data[ino][index] = new
                else:
                    copies[(ino, block)] = new
            self.problem(text, copy)

    # --- pass 2 ----------------------------------------------------------------------------------------------------

    def pass_tree(self):
        root = self.inodes.get(pfs.ROOT_INO)
        if root is None or not root.is_dir():
            self.problem("the root inode is not a directory")
            return False
        self.parent_of[pfs.ROOT_INO] = pfs.ROOT_INO
        self.traverse(pfs.ROOT_INO, pfs.ROOT_INO)
        return True

    def traverse(self, top, parent):
        """Check directory top (reached from parent; None: accept its "..") and every directory under it."""
        queue = collections.deque([(top, parent)])
        while queue:
            ino, parent = queue.popleft()
            for index in range(self.inodes[ino].size // pfs.BLOCK):
                block = self.data[ino].get(index)
                if block is None:
                    block = self.fill_hole(ino, parent, index)
                    if block is None:
                        continue
                self.check_dir_block(ino, parent, index, block, queue)

    def fill_hole(self, ino, parent, index):
        """Block index of directory ino is missing: with --repair make one (of no entries; the first block gets "."
        and ".." too) and return it; else None."""
        made = []

        def fix():
            self.ready_map()
            try:
                block = self.image.bmap(self.inodes[ino], index, alloc=True)
            except pfs.FsError:
                print("no free block left")
                return False
            data = bytearray(pfs.BLOCK)
            if index == 0:
                self.write_dots(data, ino, parent, pfs.BLOCK)
            else:
                pfs.DIRENT.pack_into(data, 0, 0, pfs.BLOCK, 0, 0)
            self.image.write_block(block, data)
            self.write_inode(ino)
            self.data[ino][index] = block
            made.append(block)
        self.problem(f"directory {self.path_of[ino]}: block {index} is a hole", fix)
        return made[0] if made else None

    def write_dots(self, data, ino, parent, reach):
        """"." and ".." as the first two entries of data, the second one's record running on to byte reach."""
        pfs.DIRENT.pack_into(data, 0, ino, pfs.dirent_size(1), 1, pfs.FILE_TYPES[st.S_IFDIR])
        data[pfs.DIRENT_HEADER:pfs.DIRENT_HEADER + 1] = b"."
        at = pfs.dirent_size(1)
        pfs.DIRENT.pack_into(data, at, parent, reach - at, 2, pfs.FILE_TYPES[st.S_IFDIR])
        data[at + pfs.DIRENT_HEADER:at + pfs.DIRENT_HEADER + 2] = b".."

    def check_dir_block(self, ino, parent, index, block, queue):
        data = bytearray(self.image.read_block(block))
        entries, bad = pfs.parse_dir_block(data)
        path, changed = self.path_of[ino], False
        if bad:
            def truncate():
                if entries:
                    at, e_ino, _, e_name, e_type = entries[-1]
                    pfs.DIRENT.pack_into(data, at, e_ino, pfs.BLOCK - at, len(e_name), e_type)
                else:
                    pfs.DIRENT.pack_into(data, 0, 0, pfs.BLOCK, 0, 0)
            changed |= self.problem(f"directory {path}: block {block}: {bad}; the entries after it are lost",
                                    truncate)
        skip_dots = False
        if index == 0 and not self.dots_ok(entries):
            def rebuild():
                first = next((e[0] for e in entries if e[0] >= 2 * pfs.dirent_size(1)), pfs.BLOCK)
                data[:first] = bytes(first)
                self.write_dots(data, ino, parent, first)
            if self.problem(f"directory {path}: block {block} does not start with '.' and '..'", rebuild):
                changed = True
                entries, bad = pfs.parse_dir_block(data)
            else:
                skip_dots = True
                self.named[ino] += 1        # counted as a repair would leave them, so that pass 4 reports no more
                self.named[parent] += 1
        previous = None
        for k, (offset, child, rec_len, name, ftype) in enumerate(entries):
            if index == 0 and k < 2:
                if not skip_dots:
                    changed |= self.check_dot(ino, parent, data, entries, k)
                previous = offset
                continue
            if not child:
                previous = offset
                continue
            text = path.rstrip("/") + "/" + name.decode("utf-8", "surrogateescape")
            fault = self.entry_fault(ino, name, child)
            if fault:
                def drop(offset=offset, rec_len=rec_len, previous=previous):
                    if previous is None:
                        pfs.DIRENT.pack_into(data, offset, 0, rec_len, 0, 0)
                    else:
                        p_ino, p_len, p_name_len, p_type = pfs.DIRENT.unpack_from(data, previous)
                        pfs.DIRENT.pack_into(data, previous, p_ino, p_len + rec_len, p_name_len, p_type)
                fixed = self.problem(f"entry {text}: {fault}", drop)
                changed |= fixed
                if not fixed or previous is None:
                    previous = offset
                continue                # not counted as a link, fixed or not: pass 4 reports what a repair leaves
            want = pfs.FILE_TYPES.get(self.inodes[child].kind) if child in self.inodes else ftype
            if ftype != want:
                def retype(offset=offset, child=child, rec_len=rec_len, name=name, want=want):
                    pfs.DIRENT.pack_into(data, offset, child, rec_len, len(name), want)
                changed |= self.problem(f"entry {text}: type {ftype}, the inode's type is {want}", retype)
            previous = offset
            self.named[child] += 1
            self.path_of.setdefault(child, text)
            if self.inodes[child].is_dir() and child not in self.parent_of:   # each directory is walked once
                self.parent_of[child] = ino
                queue.append((child, ino))
        if changed:
            self.image.write_block(block, data)

    @staticmethod
    def dots_ok(entries):
        """True when a directory's first two entries are "." and "..", both naming an inode."""
        return len(entries) >= 2 and all(e[1] and e[3] == want for e, want in zip(entries, (b".", b"..")))

    def entry_fault(self, ino, name, child):
        """Why an entry of directory ino (other than the first block's "." and "..") is wrong, or None. A directory
        already reached is a loop when it is ino or above it (following each directory's parent up), else a second
        hard link to it; either way the entry is dropped, so the tree stays a tree."""
        if name in (b".", b"..") or b"/" in name or b"\0" in name:
            return f"bad name {name!r}"
        if not 1 <= child <= self.sb.inodes:
            return f"inode {child} out of range"
        if child not in self.inodes:
            return f"points to unused inode {child}"
        if self.inodes[child].is_dir() and child in self.parent_of:
            if self.is_above(child, ino):
                return f"directory loop: leads back to {self.name(child)}"
            return f"second link to directory {self.name(child)}"
        return None

    def is_above(self, child, ino):
        """True when directory child is ino or one of the directories above it."""
        while True:
            if ino == child:
                return True
            up = self.parent_of.get(ino)
            if up is None or up == ino:
                return False
            ino = up

    def check_dot(self, ino, parent, data, entries, k):
        """Entry k (0 or 1) of a directory's first block must be "." (itself) or ".." (its parent)."""
        offset, child, rec_len, name, ftype = entries[k]
        want_name, want = (b".", ino) if k == 0 else (b"..", parent)
        path = self.path_of[ino]
        if name != want_name or not child:
            self.problem(f"directory {path}: entry {k + 1} is not {want_name.decode()!r}")
            return False
        if want is None:
            want = child                # an orphan's ".." is taken as it is, until it is reconnected
        changed = False
        if child != want:
            def fix():
                pfs.DIRENT.pack_into(data, offset, want, rec_len, len(name), ftype)
            changed = self.problem(f"directory {path}: {want_name.decode()!r} is inode {child}, should be {want}", fix)
        self.named[want] += 1           # counted as repaired, so that pass 4 reports what a repair would leave
        return changed

    # --- passes 3 and 4 --------------------------------------------------------------------------------------------

    def pass_orphans(self):
        """Inodes in use that no entry names. Without --repair the counts are kept as a repair would leave them
        (the inode freed, or named once more from /lost+found), so the passes after report only what is left."""
        lost = self.image.find(self.image.read_inode(pfs.ROOT_INO), pfs.LOST_FOUND)
        if lost not in self.inodes or not self.inodes[lost].is_dir():
            lost = None
        self.image.block_map = self.expected_blocks()       # new blocks for /lost+found come from free ones only
        for ino in sorted(self.inodes):
            if self.named[ino] or ino not in self.inodes:
                continue
            inode = self.inodes[ino]
            if inode.links == 0:
                self.problem(f"inode {ino}: deleted (link count 0) but not freed",
                             lambda ino=ino: self.image.write_inode(ino, pfs.Inode()))
                del self.inodes[ino]
                continue
            what = f"inode {ino}: a {KINDS[inode.kind]} of {inode.size} bytes in no directory"
            if lost is None:
                self.problem(what + " (and no /lost+found to put it in)")
                self.named[ino] = inode.links               # its link count is left alone: nothing to fix it to
            elif self.problem(what, lambda ino=ino, lost=lost: self.reconnect(ino, lost)):
                continue
            else:
                self.named[ino] += 1
                if inode.is_dir():
                    self.inodes[lost].links += 1    # as reconnect() raises it (in memory only: nothing is written)
            if inode.is_dir():
                self.path_of.setdefault(ino, f"(inode {ino})")
                self.parent_of[ino] = lost
                self.traverse(ino, lost)

    def reconnect(self, ino, lost):
        inode, name = self.inodes[ino], f"#{ino}"
        self.image.add_entry(lost, name, ino, pfs.FILE_TYPES[inode.kind])
        self.inodes[lost] = self.image.read_inode(lost)
        self.data[lost] = {i: b for role, i, b, _ in self.image.walk(self.inodes[lost]) if role == "data"}
        self.named[ino] += 1
        self.path_of[ino] = f"/{pfs.LOST_FOUND}/{name}"
        if inode.is_dir():
            self.inodes[lost].links += 1
            self.write_inode(lost)
            self.parent_of[ino] = lost
            self.traverse(ino, lost)    # its ".." is set to /lost+found, whose link count was raised above

    def pass_links(self):
        for ino, inode in sorted(self.inodes.items()):
            if inode.links != self.named[ino]:
                def fix(ino=ino, inode=inode):
                    inode.links = self.named[ino]
                    self.write_inode(ino)
                self.problem(f"{self.name(ino)}: link count {inode.links}, should be {self.named[ino]}", fix)

    # --- pass 5 ----------------------------------------------------------------------------------------------------

    def expected_blocks(self):
        """The block bitmap the inodes in use call for."""
        saved = self.image.block_map
        self.image.format_bitmaps()
        expected, self.image.block_map = self.image.block_map, saved
        for ino, inode in self.inodes.items():
            for _, _, block, _ in self.image.walk(inode):
                if self.image.valid_block(block):
                    pfs.bit_put(expected, block, 1)
        return expected

    def pass_bitmaps(self, disk_blocks, disk_inodes):
        blocks = self.expected_blocks()
        inodes = bytearray(len(disk_inodes))
        for n in list(range(self.sb.inodes, len(inodes) * 8)) + [ino - 1 for ino in self.inodes]:
            pfs.bit_put(inodes, n, 1)
        for what, disk, want, limit, first in (("block", disk_blocks, blocks, self.sb.blocks, 0),
                                               ("inode", disk_inodes, inodes, self.sb.inodes, 1)):
            wrong = [n for n in range(limit) if pfs.bit_get(disk, n) != pfs.bit_get(want, n)]
            for n in wrong[:MESSAGES_PER_KIND]:
                state = "in use but free" if pfs.bit_get(want, n) else "free but marked in use"
                self.problem(f"{what} {n + first}: {state} in the {what} bitmap", lambda: None)
            if len(wrong) > MESSAGES_PER_KIND:
                self.problem(f"... and {len(wrong) - MESSAGES_PER_KIND} more {what} bitmap bits wrong", lambda: None)
        self.image.block_map, self.image.inode_map = blocks, inodes
        free_blocks, free_inodes = self.image.free_counts()
        for what, stored, real in (("blocks", self.sb.free_blocks, free_blocks),
                                   ("inodes", self.sb.free_inodes, free_inodes)):
            if stored != real:
                self.problem(f"superblock: {stored} free {what}, counted {real}", lambda: None)


def check(path, partition, repair, use_copy=False):
    try:
        image = pfs.Image(path, partition, writable=repair, check=False, from_backup=use_copy)
    except (pfs.FsError, OSError) as error:
        print(f"fsck_pfs: {error}")
        return EXIT_UNUSABLE
    with image:
        sb = image.sb
        problems = sb.problems()
        if not problems and sb.blocks * pfs.SECTORS_PER_BLOCK > image.sectors:
            problems = [f"{sb.blocks} blocks do not fit the partition's {image.sectors} sectors"]
        if problems:
            for text in problems:
                print(f"superblock: {text}")
            print(f"fsck_pfs: {path}: the superblock cannot be used; nothing else was checked")
            if not use_copy:
                print("fsck_pfs: the partition's last block may hold a copy of it: try --superblock")
            return EXIT_UNUSABLE
        if not sb.state & pfs.STATE_CLEAN:
            print("superblock: not cleanly unmounted (checking everything)")
        image.load_bitmaps()
        checker = Checker(image, repair)
        check_copies(checker, use_copy)
        disk_blocks, disk_inodes = bytearray(image.block_map), bytearray(image.inode_map)
        checker.pass_inodes()
        checker.pass_duplicates()
        if checker.pass_tree():
            checker.pass_orphans()
            checker.pass_links()
        checker.pass_bitmaps(disk_blocks, disk_inodes)
        left = checker.found - checker.fixed
        if repair:
            sb.state = pfs.STATE_CLEAN | (pfs.STATE_ERRORS if left else 0)
            sb.check_time = int(time.time())
            sb.mount_count = 0
            image.flush()
        free_blocks, free_inodes = image.free_counts()
        used = f"{sb.inodes - free_inodes}/{sb.inodes} inodes, {sb.blocks - free_blocks}/{sb.blocks} blocks"
        if not checker.found:
            print(f"fsck_pfs: {path}: clean, {used}")
            return EXIT_CLEAN
        print(f"fsck_pfs: {path}: {checker.found} problems, {checker.fixed} fixed, {left} left; {used}")
        return EXIT_LEFT if left else EXIT_FIXED


def check_copies(checker, use_copy):
    """The superblock in block 1 and its copy in the last block must agree (in the fields mkfs sets). The one that
    was not used to read the file system is the one in question; a repair writes both again at the end."""
    image = checker.image
    if not image.sb.backup_block:
        return
    other = pfs.Superblock.from_bytes(image.read_block(SUPERBLOCK if use_copy else image.sb.backup_block))
    which = "the superblock in block 1" if use_copy else f"the superblock's copy in block {image.sb.backup_block}"
    reasons = other.problems()
    if not reasons and not other.same_layout(image.sb):
        reasons = ["it differs from the other in a field mkfs sets"]
    if reasons:
        checker.problem(f"{which} is damaged ({reasons[0]})", lambda: None)   # flush() writes both


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("image")
    parser.add_argument("--partition", type=int, default=1)
    parser.add_argument("--repair", action="store_true", help="fix what can be fixed")
    parser.add_argument("--superblock", action="store_true",
                        help="read the superblock from its copy in the partition's last block (block 1 is damaged)")
    args = parser.parse_args()
    return check(args.image, args.partition, args.repair, args.superblock)


if __name__ == "__main__":
    sys.exit(main())
