/* user/libpfs/mbr.c: the MBR's partition entry for a disk given to perdiaOS whole, as tools/pfs.py writes it.
 *
 * Job: pfs_mbr_partition (user/include/libpfs.h): one partition over the whole disk, as make_mbr() of tools/pfs.py and
 * DOS's FDISK place it: from the second track (cylinder 0, head 1, sector 1: LBA = the sectors per track, so the rest
 * of the first track stays free for a loader) to the disk's last sector, active (80h), of perdiaOS's type 7Fh. An entry
 * holds its first and last sectors twice: as CHS (3 bytes: the head; the sector, 1-63, with the cylinder's bits 8-9
 * on top; the cylinder's low 8 bits) for the geometry the controller gives (HDIO_GETGEO), and as an LBA with a length;
 * past cylinder 1023 CHS cannot say it and FEh FFh FFh is written, the LBA fields then counting alone.
 */
#include <libpfs.h>
#include <string.h>

/* the boot code when the sector had none: int 18h (the BIOS's "no bootable disk"), cli, hlt, a jump back to hlt */
static const unsigned char stub[6] = { 0xCD, 0x18, 0xFA, 0xF4, 0xEB, 0xFD };

/* chs: the 3 bytes of LBA in an entry's CHS field, for GEO. */
static void chs(unsigned char *out, unsigned long lba, const hd_geometry_t *geo)
{
    unsigned track = geo->heads * geo->sectors;
    unsigned long cylinder = lba / track;
    unsigned rest = (unsigned)(lba % track);

    if (cylinder > 1023) {
        out[0] = 0xFE;
        out[1] = out[2] = 0xFF;
        return;
    }
    out[0] = (unsigned char)(rest / geo->sectors);
    out[1] = (unsigned char)((rest % geo->sectors + 1) | ((unsigned)(cylinder >> 8) << 6));
    out[2] = (unsigned char)cylinder;
}

/* put32: VALUE as 4 little-endian bytes at OUT. */
static void put32(unsigned char *out, unsigned long value)
{
    memcpy(out, &value, 4);
}

unsigned long pfs_mbr_partition(unsigned char *mbr, unsigned long total, const hd_geometry_t *geo)
{
    unsigned char *e = mbr + PFS_MBR_TABLE;
    unsigned long start = geo->sectors, count;

    if (geo->heads == 0 || geo->sectors == 0 || total <= start + 64)
        return 0;
    count = total - start;
    if (mbr[PFS_MBR_SIGNATURE] != 0x55 || mbr[PFS_MBR_SIGNATURE + 1] != 0xAA) {
        memset(mbr, 0, PFS_MBR_CODE);
        memcpy(mbr, stub, sizeof stub);
    }
    memset(e, 0, 4 * PFS_MBR_ENTRY);
    e[0] = PFS_PART_ACTIVE;
    chs(e + 1, start, geo);
    e[4] = PFS_PART_TYPE;
    chs(e + 5, start + count - 1, geo);
    put32(e + 8, start);
    put32(e + 12, count);
    mbr[PFS_MBR_SIGNATURE] = 0x55;
    mbr[PFS_MBR_SIGNATURE + 1] = 0xAA;
    return count;
}
