/* user/fsck/tree.c: /bin/fsck's passes 2, 3 and 4: the directory tree, the inodes in no directory, the link counts.
 *
 * Job: the half of fsck (user/bin/fsck.c has the other, and the plan of the passes) that reads directories, as
 * tools/fsck_pfs.py's pass_tree, pass_orphans and pass_links do. The walk is breadth first from the root over the
 * table dirs (each directory with the one it was reached from, so that a loop is told from a second link by
 * following parents up); each entry is checked and counted for the inode it names (named), and a directory named for
 * the first time joins the table. An inode in use that no entry names is freed (no links) or put in /lost+found as
 * "#N", its ".." then made /lost+found. Problems are said and fixed as fsck.c's say and done do. Messages name the
 * directory by its inode, not its path (TECH_DEBT.md TD-492).
 */
#include <libpfs.h>
#include <stdio.h>
#include <string.h>
#include "fsck.h"

/* parse: the entries of the directory block in DIR (their offsets in OFFS); 0, or the offset of the first entry
 * that does not fit (its header past the block, a record length that is odd, short or past the block, a name
 * longer than its record) plus 1. */
static unsigned parse(unsigned *n)
{
    unsigned at = 0;
    pfs_dirent *d;

    *n = 0;
    while (at < PFS_BLOCK) {
        d = (pfs_dirent *)(dir + at);
        if (at + PFS_DIRENT_HEADER > PFS_BLOCK || d->rec_len < PFS_DIRENT_HEADER || (d->rec_len & 1)
            || at + d->rec_len > PFS_BLOCK
            || (d->ino && (d->name_len == 0 || ((PFS_DIRENT_HEADER + d->name_len + 1) & ~1u) > d->rec_len)))
            return at + 1;
        offs[(*n)++] = at;
        at += d->rec_len;
    }
    return 0;
}

static pfs_dirent *entry(unsigned k)
{
    return (pfs_dirent *)(dir + offs[k]);
}

/* is_name: entry K's name is TEXT. */
static int is_name(unsigned k, const char *text)
{
    return entry(k)->name_len == strlen(text) && memcmp(dir + offs[k] + PFS_DIRENT_HEADER, text,
                                                        entry(k)->name_len) == 0;
}

/* bad_char: entry K's name holds a "/" or a NUL. */
static int bad_char(unsigned k)
{
    const char *p = dir + offs[k] + PFS_DIRENT_HEADER;
    unsigned i;

    for (i = 0; i < entry(k)->name_len; i++)
        if (p[i] == '/' || p[i] == 0)
            return 1;
    return 0;
}

/* put_entry: a directory entry at AT of DIR. */
static void put_entry(unsigned at, unsigned ino, unsigned rec, const char *text, unsigned type)
{
    pfs_dirent *d = (pfs_dirent *)(dir + at);

    d->ino = ino;
    d->rec_len = rec;
    d->name_len = (unsigned char)strlen(text);
    d->type = (unsigned char)type;
    memcpy(dir + at + PFS_DIRENT_HEADER, text, d->name_len);
}

/* write_dots: "." (INO) and ".." (PARENT) at the start of DIR, the second's record running to REACH. */
static void write_dots(unsigned ino, unsigned parent, unsigned reach)
{
    put_entry(0, ino, 8, ".", PFS_DIR_TYPE);
    put_entry(8, parent, reach - 8, "..", PFS_DIR_TYPE);
}

/* parent_of: the directory INO was reached from (0: not known). */
static unsigned parent_of(unsigned ino)
{
    unsigned i;

    for (i = 0; i < ndirs; i++)
        if (dirs[i].ino == ino)
            return dirs[i].parent;
    return 0;
}

/* is_above: directory CHILD is INO or above it. */
static int is_above(unsigned child, unsigned ino)
{
    unsigned up;

    for (;;) {
        if (ino == child)
            return 1;
        up = parent_of(ino);
        if (!up || up == ino)
            return 0;
        ino = up;
    }
}

/* add_dir: directory INO, reached from PARENT, joins the walk. */
static void add_dir(unsigned ino, unsigned parent)
{
    kinds[ino >> 1] |= (unsigned char)(REACHED << ((ino & 1) << 2));
    if (ndirs == DIRS_MAX) {
        say("directory inode %u: more than %u directories: not walked", ino, DIRS_MAX);
        done(0);
        return;
    }
    dirs[ndirs].ino = ino;
    dirs[ndirs++].parent = parent;
}

/* fault: why entry K (inode CHILD) of directory INO is wrong, or 0. */
static const char *fault(unsigned ino, unsigned k, unsigned child)
{
    if (is_name(k, ".") || is_name(k, "..") || bad_char(k))
        return "a bad name";
    if (child > ninodes)
        return "an inode out of range";
    if (!kind(child))
        return "an unused inode";
    if (kind(child) == PFS_DIR_TYPE && reached(child))
        return is_above(child, ino) ? "a directory loop" : "a second link to a directory";
    return 0;
}

/* check_dir_block: the entries of block INDEX (B on the disk) of directory INO, reached from PARENT (0: whatever its
 * ".." says): their sizes; "." and ".." first; each names an inode in use, of its type, and is counted for it; a
 * directory named for the first time joins the walk. */
static void check_dir_block(unsigned ino, unsigned parent, unsigned long index, unsigned long b)
{
    unsigned n, k, bad, child, want, prev = 0xFFFF, first;
    int changed = 0, skip_dots = 0;
    const char *why;
    pfs_dirent *d;

    if (pfs_read(b, dir) < 0) {
        say("directory inode %u: block %lu cannot be read", ino, b);
        done(0);
        return;
    }
    bad = parse(&n);
    if (bad) {
        say("directory inode %u: block %lu: the entry at %u is damaged; the entries after it are lost", ino, b, bad - 1);
        done(repair);
        if (repair) {
            if (n)
                entry(n - 1)->rec_len = PFS_BLOCK - offs[n - 1];
            else
                put_entry(0, 0, PFS_BLOCK, "", 0);
            changed = 1;
        }
    }
    if (index == 0 && !(n >= 2 && entry(0)->ino && is_name(0, ".") && entry(1)->ino && is_name(1, ".."))) {
        say("directory inode %u: block %lu does not start with '.' and '..'", ino, b);
        done(repair);
        if (repair) {
            for (k = 0; k < n && offs[k] < 16; k++)
                ;
            first = k < n ? offs[k] : PFS_BLOCK;
            memset(dir, 0, first);
            write_dots(ino, parent ? parent : ino, first);
            parse(&n);
            changed = 1;
        } else {
            skip_dots = 1;              /* counted as a repair would leave them, so that pass 4 reports no more */
            count(ino);
            count(parent);
        }
    }
    for (k = 0; k < n; k++) {
        d = entry(k);
        child = d->ino;
        if (index == 0 && k < 2) {
            if (!skip_dots) {
                want = k ? parent : ino;
                if (!want)
                    want = child;       /* an orphan's "..": taken as it is */
                if (child != want) {
                    say("directory inode %u: '%s' is inode %u, should be %u", ino, k ? ".." : ".", child, want);
                    done(repair);
                    if (repair) {
                        d->ino = want;
                        changed = 1;
                    }
                }
                count(want);
            }
            prev = offs[k];
            continue;
        }
        if (!child) {
            prev = offs[k];
            continue;
        }
        memcpy(name, dir + offs[k] + PFS_DIRENT_HEADER, d->name_len);
        name[d->name_len] = 0;
        why = fault(ino, k, child);
        if (why) {
            say("directory inode %u: entry %s: %s (inode %u)", ino, name, why, child);
            done(repair);
            if (repair) {
                if (prev == 0xFFFF) {
                    d->ino = 0;
                    d->name_len = d->type = 0;
                } else
                    ((pfs_dirent *)(dir + prev))->rec_len += d->rec_len;
                changed = 1;
            }
            if (!repair || prev == 0xFFFF)
                prev = offs[k];
            continue;               /* not counted, fixed or not: pass 4 reports what a repair leaves */
        }
        want = kind(child);
        if (d->type != want) {
            say("directory inode %u: entry %s: type %u, the inode's type is %u", ino, name, d->type, want);
            done(repair);
            if (repair) {
                d->type = (unsigned char)want;
                changed = 1;
            }
        }
        prev = offs[k];
        count(child);
        if (want == PFS_DIR_TYPE && !reached(child))
            add_dir(child, ino);
    }
    if (changed && repair)
        pfs_write(b, dir);
}

/* check_dir: each block of directory INO, reached from PARENT; a hole is filled with -y. */
static void check_dir(unsigned ino, unsigned parent)
{
    pfs_inode inode;
    unsigned long index, blocks, b;

    if (pfs_read_inode(&sb, ino, &inode) < 0)
        return;
    blocks = inode.size >> PFS_BLOCK_SHIFT;
    for (index = 0; index < blocks; index++) {
        b = bmap(&inode, index, 0);
        if (!b) {
            say("directory inode %u: block %lu is a hole", ino, index);
            if (!repair || (b = bmap(&inode, index, 1)) == 0) {
                done(0);
                continue;
            }
            memset(dir, 0, PFS_BLOCK);
            if (index == 0)
                write_dots(ino, parent ? parent : ino, PFS_BLOCK);
            else
                put_entry(0, 0, PFS_BLOCK, "", 0);
            done(pfs_write(b, dir) == 0 && pfs_write_inode(&sb, ino, &inode) == 0);
        }
        check_dir_block(ino, parent, index, b);
    }
}

/* walk_dirs: the directories that have joined the walk and are not yet checked, breadth first. */
static void walk_dirs(void)
{
    unsigned i;

    while (walked < ndirs) {
        i = walked++;
        check_dir(dirs[i].ino, dirs[i].parent);
    }
}

/* pass_tree: pass 2; 0 when there is no root directory to walk. */
int pass_tree(void)
{
    if (kind(PFS_ROOT_INO) != PFS_DIR_TYPE) {
        say("the root inode is not a directory");
        done(0);
        return 0;
    }
    add_dir(PFS_ROOT_INO, PFS_ROOT_INO);
    walk_dirs();
    return 1;
}

/* find_lost: the inode /lost+found names, when it is a directory; else 0. */
static unsigned find_lost(void)
{
    pfs_inode root;
    unsigned long index, b;
    unsigned n, k;

    if (pfs_read_inode(&sb, PFS_ROOT_INO, &root) < 0)
        return 0;
    for (index = 0; index < root.size >> PFS_BLOCK_SHIFT; index++) {
        b = bmap(&root, index, 0);
        if (!b || pfs_read(b, dir) < 0)
            continue;
        parse(&n);
        for (k = 0; k < n; k++)
            if (entry(k)->ino && entry(k)->ino <= ninodes && is_name(k, "lost+found"))
                return kind(entry(k)->ino) == PFS_DIR_TYPE ? entry(k)->ino : 0;
    }
    return 0;
}

/* add_entry: the entry TEXT -> INO (of TYPE) in directory DIR_INO: in the first gap big enough, else in a new block
 * at its end. 1 when done. */
static int add_entry(unsigned dir_ino, const char *text, unsigned ino, unsigned type)
{
    pfs_inode d;
    unsigned long index, blocks, b;
    unsigned n, k, used, need = (PFS_DIRENT_HEADER + strlen(text) + 1) & ~1u, rec;

    if (pfs_read_inode(&sb, dir_ino, &d) < 0)
        return 0;
    blocks = d.size >> PFS_BLOCK_SHIFT;
    for (index = 0; index < blocks; index++) {
        b = bmap(&d, index, 0);
        if (!b || pfs_read(b, dir) < 0)
            continue;
        parse(&n);
        for (k = 0; k < n; k++) {
            used = entry(k)->ino ? (PFS_DIRENT_HEADER + entry(k)->name_len + 1) & ~1u : 0;
            rec = entry(k)->rec_len;
            if (rec - used >= need) {
                if (used)
                    entry(k)->rec_len = used;
                put_entry(offs[k] + used, ino, rec - used, text, type);
                return pfs_write(b, dir) == 0;
            }
        }
    }
    b = bmap(&d, blocks, 1);
    if (!b)
        return 0;
    memset(dir, 0, PFS_BLOCK);
    put_entry(0, ino, PFS_BLOCK, text, type);
    d.size += PFS_BLOCK;
    return pfs_write(b, dir) == 0 && pfs_write_inode(&sb, dir_ino, &d) == 0;
}

/* reconnect: inode INO (of TYPE) named "#INO" in /lost+found; a directory raises /lost+found's links. 1 when done. */
static int reconnect(unsigned ino, unsigned type)
{
    char text[8];
    pfs_inode l;

    snprintf(text, sizeof text, "#%u", ino);
    if (!add_entry(lost, text, ino, type))
        return 0;
    count(ino);
    if (type == PFS_DIR_TYPE) {
        if (pfs_read_inode(&sb, lost, &l) < 0)
            return 0;
        l.links++;
        return pfs_write_inode(&sb, lost, &l) == 0;
    }
    return 1;
}

/* unclaim: the visitor of a freed inode: its blocks are free. */
static int unclaim(unsigned long *p, int is_table, unsigned long index)
{
    (void)is_table;
    (void)index;
    if (valid(*p))
        set_bit(claimed, *p, 0);
    return 0;
}

/* pass_orphans: pass 3. Without -y the counts are kept as a repair would leave them, so later passes report only
 * what is left. */
void pass_orphans(void)
{
    unsigned ino, type, ok;

    lost = find_lost();
    for (ino = 1; ino <= ninodes && ino; ino++) {
        type = kind(ino);
        if (!type || named[ino] || pfs_read_inode(&sb, ino, &cur) < 0)
            continue;
        cur_ino = ino;
        if (cur.links == 0) {
            say("inode %u: deleted (link count 0) but not freed", ino);
            walk(unclaim);
            set_kind(ino, 0);
            memset(&cur, 0, sizeof cur);
            done(repair && pfs_write_inode(&sb, ino, &cur) == 0);
            continue;
        }
        say("inode %u: a %s of %lu bytes in no directory", ino, kind_names[type], cur.size);
        if (!lost) {
            printf(" (and no /lost+found to put it in)");
            done(0);
            named[ino] = (unsigned char)(cur.links > 255 ? 255 : cur.links);
        } else {
            ok = repair && reconnect(ino, type);
            done(ok);
            if (!ok) {
                count(ino);
                if (type == PFS_DIR_TYPE)
                    lost_extra++;
            }
        }
        if (type == PFS_DIR_TYPE) {
            add_dir(ino, lost);
            walk_dirs();
        }
    }
}

/* pass_links: pass 4, a block of the inode table at a time. */
void pass_links(void)
{
    unsigned long t;
    unsigned k, ino, want, links;
    int changed;
    pfs_inode *inode;

    for (t = 0; t < sb.inode_table_blocks; t++) {
        for (k = 0; k < PFS_INODES_PER_BLOCK; k++)
            if (kind((unsigned)(t << 4) + k + 1))
                break;
        if (k == PFS_INODES_PER_BLOCK || pfs_read(sb.inode_table + t, table) < 0)
            continue;
        changed = 0;
        for (k = 0; k < PFS_INODES_PER_BLOCK; k++) {
            ino = (unsigned)(t << 4) + k + 1;
            if (!kind(ino))
                continue;
            inode = (pfs_inode *)(table + k * PFS_INODE_SIZE);
            want = named[ino];
            links = inode->links + (ino == lost ? lost_extra : 0);
            if (links == want || (want == 255 && links >= 255))
                continue;
            say("inode %u: link count %u, should be %u", ino, links, want);
            done(repair);
            inode->links = want;
            changed = 1;
        }
        if (changed && repair)
            pfs_write(sb.inode_table + t, table);
    }
}

