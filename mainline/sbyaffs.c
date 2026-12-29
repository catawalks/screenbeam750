/*
 * sbyaffs - read a YAFFS2 file system straight from an MTD partition, in user space.
 *
 *   sbyaffs list  /dev/mtdN            print the live objects
 *   sbyaffs extract /dev/mtdN <dir>    copy the whole tree into <dir>
 *
 * Mainline Linux has no YAFFS2. The ScreenBeam's /opt is YAFFS2 (written by the vendor
 * 2.6.12 kernel), so this tool is how a mainline kernel gets at it: it never writes to the
 * flash, it only uses read() and the MEMREADOOB ioctl.
 *
 * Layout assumed (what the vendor kernel wrote): 2048-byte chunks, 64 per block, tags
 * without ECC in the 16 spare bytes after the block-status byte (yaffs_packed_tags2_tags_only,
 * little endian). The mainline driver rtd1185_nand hands those out as spare bytes 1..16.
 *
 * Method: the same backwards scan YAFFS2 does at mount time. Every used chunk carries a block
 * sequence number; going from the newest chunk to the oldest, the first header seen for an
 * object and the first copy seen of each data chunk are the live ones.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <mtd/mtd-user.h>

#define CHUNK		2048
#define SEQ_UNUSED	0xffffffffu
#define SEQ_LOWEST	0x00001000u
#define SEQ_HIGHEST	0xefffff00u
#define EXTRA_HEADER	0x80000000u
#define EXTRA_SHRINK	0x40000000u
#define EXTRA_SHADOWS	0x20000000u
#define ALL_EXTRA	0xe0000000u
#define OBJ_TYPE_SHIFT	28
#define OBJ_ID_MASK	0x0fffffffu

#define T_FILE 1
#define T_SYMLINK 2
#define T_DIR 3
#define T_HARDLINK 4
#define T_SPECIAL 5

#define OBJ_ROOT 1
#define OBJ_LOSTFOUND 2
#define OBJ_UNLINKED 3
#define OBJ_DELETED 4

struct tags { uint32_t seq, obj, chunk, nbytes; };

struct chunk {			/* one used chunk on flash */
	uint32_t seq, page, obj, chunk, nbytes;
	uint8_t is_hdr;
};

struct obj {
	uint32_t id, parent, type, mode, uid, gid, mtime, size, equiv;
	uint32_t hdr_page;
	char name[256];
	char alias[160];
	uint32_t *pages;	/* page of each data chunk (index chunk-1), 0xffffffff = hole */
	uint32_t *lens;
	uint32_t npages;
	int have_hdr, dead, done;
	struct obj *next;
};

static int fd;
static struct mtd_info_user mi;
static struct obj *objs[4096];
static unsigned long n_objs;

static uint32_t le32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static struct obj *obj_get(uint32_t id, int create)
{
	struct obj *o;

	for (o = objs[id & 4095]; o; o = o->next)
		if (o->id == id)
			return o;
	if (!create)
		return NULL;
	o = calloc(1, sizeof(*o));
	if (!o) { perror("calloc"); exit(1); }
	o->id = id;
	o->next = objs[id & 4095];
	objs[id & 4095] = o;
	n_objs++;
	return o;
}

static int read_page(uint32_t page, uint8_t *buf)
{
	ssize_t n = pread(fd, buf, CHUNK, (off_t)page * CHUNK);

	if (n != CHUNK) {
		fprintf(stderr, "page %u: read %s\n", page, n < 0 ? strerror(errno) : "short");
		return -1;
	}
	return 0;
}

static int read_tags(uint32_t page, struct tags *t)
{
	uint8_t oob[64];
	struct mtd_oob_buf ob = { .start = page * CHUNK, .length = 17, .ptr = oob };

	if (ioctl(fd, MEMREADOOB, &ob) < 0)
		return -1;
	t->seq = le32(oob + 1);
	t->obj = le32(oob + 5);
	t->chunk = le32(oob + 9);
	t->nbytes = le32(oob + 13);
	return 0;
}

static int cmp_newest_first(const void *a, const void *b)
{
	const struct chunk *x = a, *y = b;

	if (x->seq != y->seq)
		return x->seq < y->seq ? 1 : -1;
	return x->page < y->page ? 1 : (x->page > y->page ? -1 : 0);
}

static void parse_header(struct obj *o, const uint8_t *h)
{
	o->type = le32(h);
	o->parent = le32(h + 4);
	memcpy(o->name, h + 10, 255);
	o->name[255] = 0;
	o->mode = le32(h + 268);
	o->uid = le32(h + 272);
	o->gid = le32(h + 276);
	o->mtime = le32(h + 284);
	o->size = le32(h + 292);
	o->equiv = le32(h + 296);
	memcpy(o->alias, h + 300, 159);
	o->alias[159] = 0;
}

static void obj_set_chunk(struct obj *o, uint32_t chunk, uint32_t page, uint32_t len)
{
	if (chunk > o->npages) {
		uint32_t n = chunk + 64, i;

		o->pages = realloc(o->pages, n * sizeof(uint32_t));
		o->lens = realloc(o->lens, n * sizeof(uint32_t));
		if (!o->pages || !o->lens) { perror("realloc"); exit(1); }
		for (i = o->npages; i < n; i++) {
			o->pages[i] = 0xffffffff;
			o->lens[i] = 0;
		}
		o->npages = n;
	}
	if (o->pages[chunk - 1] == 0xffffffff) {	/* newest copy wins */
		o->pages[chunk - 1] = page;
		o->lens[chunk - 1] = len;
	}
}

static int scan(void)
{
	uint32_t npages = mi.size / CHUNK, ppb = mi.erasesize / CHUNK;
	uint32_t page, nchunks = 0, cap = 4096, i;
	struct chunk *c = malloc(cap * sizeof(*c));
	uint8_t buf[CHUNK];
	struct tags t;
	unsigned long used_blocks = 0, hdrs = 0;

	if (!c) { perror("malloc"); return -1; }

	for (page = 0; page < npages; page++) {
		if (read_tags(page, &t)) {
			fprintf(stderr, "page %u: tags: %s\n", page, strerror(errno));
			return -1;
		}
		if (t.seq == SEQ_UNUSED) {
			/* chunks are written in order: the rest of the block is empty */
			page |= ppb - 1;
			continue;
		}
		if (t.seq < SEQ_LOWEST || t.seq > SEQ_HIGHEST) {
			page |= ppb - 1;		/* checkpoint or foreign block */
			continue;
		}
		if (!(page & (ppb - 1)))
			used_blocks++;
		if (nchunks == cap) {
			cap *= 2;
			c = realloc(c, cap * sizeof(*c));
			if (!c) { perror("realloc"); return -1; }
		}
		c[nchunks].seq = t.seq;
		c[nchunks].page = page;
		c[nchunks].nbytes = t.nbytes;
		if (t.chunk & EXTRA_HEADER) {
			c[nchunks].is_hdr = 1;
			c[nchunks].obj = t.obj & OBJ_ID_MASK;
			c[nchunks].chunk = 0;
		} else {
			c[nchunks].is_hdr = (t.chunk == 0);
			c[nchunks].obj = t.obj;
			c[nchunks].chunk = t.chunk;
		}
		nchunks++;
	}

	qsort(c, nchunks, sizeof(*c), cmp_newest_first);

	for (i = 0; i < nchunks; i++) {
		struct obj *o = obj_get(c[i].obj, 1);

		if (c[i].is_hdr) {
			if (o->have_hdr)
				continue;		/* an older header */
			if (read_page(c[i].page, buf))
				return -1;
			parse_header(o, buf);
			o->have_hdr = 1;
			o->hdr_page = c[i].page;
			if (o->parent == OBJ_UNLINKED || o->parent == OBJ_DELETED)
				o->dead = 1;
			hdrs++;
		} else if (c[i].chunk) {
			obj_set_chunk(o, c[i].chunk, c[i].page, c[i].nbytes);
		}
	}
	free(c);
	fprintf(stderr, "sbyaffs: %u pages, %lu blocks in use, %u chunks, %lu objects\n",
		npages, used_blocks, nchunks, hdrs);
	return 0;
}

/* path of an object, built from its parents; returns -1 for detached/deleted ones */
static int obj_path(struct obj *o, char *out, size_t max)
{
	char tmp[4096];
	size_t pos = sizeof(tmp) - 1;
	int depth = 0;

	tmp[pos] = 0;
	while (o && o->id != OBJ_ROOT) {
		size_t l;

		if (!o->have_hdr || o->dead || ++depth > 64)
			return -1;
		if (o->id == OBJ_LOSTFOUND)
			strcpy(o->name, "lost+found");
		l = strlen(o->name);
		if (!l || l + 1 > pos)
			return -1;
		pos -= l;
		memcpy(tmp + pos, o->name, l);
		tmp[--pos] = '/';
		o = obj_get(o->parent, 0);
	}
	if (!o)
		return -1;
	if (strlen(tmp + pos) + 1 > max)
		return -1;
	strcpy(out, tmp + pos);
	return 0;
}

static unsigned long n_files, n_dirs, n_links, n_bytes, n_err;

static int extract_file(struct obj *o, const char *path)
{
	uint8_t buf[CHUNK];
	uint32_t nchunks = (o->size + CHUNK - 1) / CHUNK, i;
	int out = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);

	if (out < 0) {
		fprintf(stderr, "%s: %s\n", path, strerror(errno));
		return -1;
	}
	for (i = 0; i < nchunks; i++) {
		uint32_t want = (i == nchunks - 1) ? o->size - i * CHUNK : CHUNK;

		if (i < o->npages && o->pages[i] != 0xffffffff) {
			if (read_page(o->pages[i], buf)) { close(out); return -1; }
			if (o->lens[i] < want)
				memset(buf + o->lens[i], 0, want - o->lens[i]);
		} else {
			memset(buf, 0, CHUNK);		/* hole */
		}
		if (pwrite(out, buf, want, (off_t)i * CHUNK) != (ssize_t)want) {
			fprintf(stderr, "%s: write: %s\n", path, strerror(errno));
			close(out);
			return -1;
		}
	}
	if (ftruncate(out, o->size))
		perror("ftruncate");
	close(out);
	n_bytes += o->size;
	return 0;
}

static void finish(struct obj *o, const char *path)
{
	struct timeval tv[2] = { { o->mtime, 0 }, { o->mtime, 0 } };

	if (lchown(path, o->uid, o->gid)) { /* not fatal */ }
	if (o->type != T_SYMLINK) {
		chmod(path, o->mode & 07777);
		utimes(path, tv);
	}
}

/* pass: 0 directories (parents first by repeated sweeps), 1 files/symlinks, 2 hard links */
static void walk(const char *root, int list)
{
	char rel[4096], path[8192];
	int pass, progress, h;
	struct obj *o;

	for (pass = 0; pass < 3; pass++) {
		do {
			progress = 0;
			for (h = 0; h < 4096; h++) for (o = objs[h]; o; o = o->next) {
				if (o->done || o->id <= OBJ_DELETED || !o->have_hdr || o->dead)
					continue;
				if (pass == 0 && o->type != T_DIR)
					continue;
				if (pass == 1 && o->type == T_HARDLINK)
					continue;
				if (obj_path(o, rel, sizeof(rel)))
					continue;
				if (o->type == T_DIR) {
					struct obj *p = obj_get(o->parent, 0);

					if (p && p->id != OBJ_ROOT && !p->done)
						continue;	/* parent first */
				}
				o->done = 1;
				progress = 1;
				if (list) {
					printf("%c %06o %8u %s%s%s\n", "?fldhs"[o->type > 5 ? 0 : o->type],
					       o->mode & 07777, o->type == T_FILE ? o->size : 0, rel,
					       o->type == T_SYMLINK ? " -> " : "",
					       o->type == T_SYMLINK ? o->alias : "");
					continue;
				}
				snprintf(path, sizeof(path), "%s%s", root, rel);
				switch (o->type) {
				case T_DIR:
					if (mkdir(path, 0700) && errno != EEXIST) {
						fprintf(stderr, "%s: %s\n", path, strerror(errno));
						n_err++;
					}
					finish(o, path);
					n_dirs++;
					break;
				case T_FILE:
					if (extract_file(o, path))
						n_err++;
					else
						finish(o, path);
					n_files++;
					break;
				case T_SYMLINK:
					unlink(path);
					if (symlink(o->alias, path)) {
						fprintf(stderr, "%s: %s\n", path, strerror(errno));
						n_err++;
					}
					finish(o, path);
					n_links++;
					break;
				case T_HARDLINK: {
					struct obj *t = obj_get(o->equiv, 0);
					char trel[4096], tpath[8192];

					if (!t || obj_path(t, trel, sizeof(trel))) { n_err++; break; }
					snprintf(tpath, sizeof(tpath), "%s%s", root, trel);
					unlink(path);
					if (link(tpath, path)) {
						fprintf(stderr, "%s: %s\n", path, strerror(errno));
						n_err++;
					}
					n_links++;
					break;
				}
				default:
					fprintf(stderr, "%s: special file skipped\n", rel);
				}
			}
		} while (progress && pass == 0);
	}
}

int main(int argc, char **argv)
{
	int list;

	if (argc < 3 || (strcmp(argv[1], "list") && strcmp(argv[1], "extract")) ||
	    (!strcmp(argv[1], "extract") && argc < 4)) {
		fprintf(stderr, "usage: sbyaffs list <mtd> | sbyaffs extract <mtd> <dir>\n");
		return 2;
	}
	list = !strcmp(argv[1], "list");
	fd = open(argv[2], O_RDONLY);
	if (fd < 0) { perror(argv[2]); return 1; }
	if (ioctl(fd, MEMGETINFO, &mi) < 0) { perror("MEMGETINFO"); return 1; }
	if (mi.writesize != CHUNK || mi.erasesize % CHUNK) {
		fprintf(stderr, "unexpected geometry: page %u, block %u\n", mi.writesize, mi.erasesize);
		return 1;
	}
	if (scan())
		return 1;
	if (!list)
		mkdir(argv[3], 0755);
	walk(list ? "" : argv[3], list);
	if (!list)
		fprintf(stderr, "sbyaffs: %lu files (%lu bytes), %lu directories, %lu links, %lu errors\n",
			n_files, n_bytes, n_dirs, n_links, n_err);
	return n_err ? 1 : 0;
}
