// archivos-udffuse: mini servidor FUSE3 de solo lectura para imágenes UDF
// (ECMA-167 / UDF 1.02+, p. ej. ISOs de juegos creadas con UltraISO que no
// tienen área ISO9660 y que fuseiso no puede montar).
//
// Uso: archivos-udffuse <imagen.iso> <punto-de-montaje> [opciones FUSE extra]
//
// Implementación propia y acotada: lee el Anchor/VDS/LVD/FSD, recorre File
// Entries (tag 261) y Extended File Entries (tag 266), directorios con File
// Identifier Descriptors (tag 257) y datos mediante allocation descriptors
// short_ad (8 bytes) o long_ad (16 bytes), incluyendo extensiones (tipo 3)
// y huecos no grabados (tipo 1 = ceros). Sólo lectura, sin escritura.

#define FUSE_USE_VERSION 31

#include <fuse3/fuse.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <unistd.h>
#include <vector>

namespace {

constexpr uint32_t kSector = 2048;
constexpr uint64_t kMaxDirBytes = 64ULL * 1024 * 1024;
constexpr uint64_t kMaxContBytes = 256ULL * 1024;
constexpr int kMaxDepth = 64;

uint16_t le16(const uint8_t *p)
{
    return uint16_t(p[0]) | (uint16_t(p[1]) << 8);
}

uint32_t le32(const uint8_t *p)
{
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

uint64_t le64(const uint8_t *p)
{
    return uint64_t(le32(p)) | (uint64_t(le32(p + 4)) << 32);
}

struct Partition {
    bool valid = false;
    uint32_t startSector = 0;
    uint32_t lengthSectors = 0;
};

struct Extent {
    uint8_t type = 0; // 0 = grabado, 1 = no grabado (ceros)
    uint32_t len = 0;
    uint32_t lb = 0;
    uint16_t part = 0;
};

struct Node {
    std::string name;
    bool isDir = false;
    uint64_t size = 0;
    uint32_t ino = 0;
    int64_t mtime = 0;
    std::vector<Extent> extents;
    std::vector<std::unique_ptr<Node>> children;
    Node *parent = nullptr;
};

struct Volume {
    int fd = -1;
    uint64_t imageSize = 0;
    uint32_t blockSize = kSector;
    std::vector<Partition> partitions; // indexado por partition number
    Node root;
    uint32_t nextIno = 1;
};

Volume g_vol;

bool preadAll(int fd, void *buf, uint64_t len, uint64_t off)
{
    uint8_t *out = static_cast<uint8_t *>(buf);
    uint64_t done = 0;
    while (done < len) {
        const ssize_t n = ::pread(fd, out + done, size_t(len - done), off_t(off + done));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        if (n == 0)
            return false;
        done += uint64_t(n);
    }
    return true;
}

bool readAt(uint64_t off, void *buf, uint64_t len)
{
    if (off > g_vol.imageSize || len > g_vol.imageSize - off)
        return false;
    return preadAll(g_vol.fd, buf, len, off);
}

uint64_t partOffset(const Partition &p, uint32_t lb)
{
    return uint64_t(p.startSector) * kSector + uint64_t(lb) * g_vol.blockSize;
}

uint16_t tagId(const uint8_t *b)
{
    return le16(b);
}

struct FileEntry {
    bool valid = false;
    uint8_t fileType = 0;
    uint16_t flags = 0;
    uint64_t infoLen = 0;
    uint32_t lenEa = 0;
    uint32_t lenAd = 0;
    int64_t mtime = 0;
    const uint8_t *ad = nullptr;
    bool longAd = false;
};

int64_t udfTimestampToEpoch(const uint8_t *t)
{
    // udf_timestamp_t: typeAndTimeZone(2), year(2), month, day, hour, minute, second, centiseconds, hundredsMicro, micro
    const uint16_t tzType = le16(t);
    const int type = (tzType >> 12) & 0x0f;
    if (type != 1 && type != 2)
        return 0;
    const int year = le16(t + 2);
    const int month = t[4];
    const int day = t[5];
    const int hour = t[6];
    const int minute = t[7];
    const int second = t[8];
    if (year < 1970 || year > 2200 || month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60)
        return 0;
    struct tm tm {};
    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = minute;
    tm.tm_sec = std::min(second, 59);
    int tzMinutes = int(tzType & 0x0fff);
    if (tzMinutes & 0x800)
        tzMinutes -= 0x1000;
    tm.tm_gmtoff = long(tzMinutes) * 60;
    const time_t tt = timegm(&tm);
    return tt > 0 ? int64_t(tt) : 0;
}

FileEntry parseFileEntry(const uint8_t *block)
{
    FileEntry fe;
    const uint16_t id = tagId(block);
    if (id != 261 && id != 266)
        return fe;
    fe.valid = true;
    fe.fileType = block[16 + 11];
    fe.flags = le16(block + 16 + 18);
    fe.infoLen = le64(block + 56);
    fe.longAd = (fe.flags & 0x0001) != 0;
    if (id == 261) {
        fe.lenEa = le32(block + 168);
        fe.lenAd = le32(block + 172);
        fe.mtime = udfTimestampToEpoch(block + 84);
        const uint32_t adOff = 176 + fe.lenEa;
        if (adOff <= kSector && fe.lenAd <= kSector - adOff)
            fe.ad = block + adOff;
        else
            fe.valid = false;
    } else { // Extended File Entry (tag 266)
        fe.lenEa = le32(block + 208);
        fe.lenAd = le32(block + 212);
        fe.mtime = udfTimestampToEpoch(block + 92);
        const uint32_t adOff = 216 + fe.lenEa;
        if (adOff <= kSector && fe.lenAd <= kSector - adOff)
            fe.ad = block + adOff;
        else
            fe.valid = false;
    }
    return fe;
}

std::vector<Extent> parseAllocationDescriptors(const uint8_t *data, size_t len, bool longAd, int depth);

std::vector<Extent> parseAllocationDescriptors(const uint8_t *data, size_t len, bool longAd, int depth)
{
    std::vector<Extent> out;
    if (!data || depth > 4)
        return out;
    const size_t step = longAd ? 16 : 8;
    for (size_t p = 0; p + step <= len; p += step) {
        const uint32_t rawLen = le32(data + p);
        const uint8_t type = uint8_t(rawLen >> 30);
        const uint32_t elen = rawLen & 0x3fffffffU;
        uint32_t lb = 0;
        uint16_t part = 0;
        if (longAd) {
            lb = le32(data + p + 4);
            part = le16(data + p + 8);
        } else {
            lb = le32(data + p + 4);
        }
        if (type == 3) {
            // Continuación de la lista de allocation descriptors.
            if (elen == 0 || part >= g_vol.partitions.size() || !g_vol.partitions[part].valid)
                continue;
            const uint64_t readLen = std::min<uint64_t>(elen, kMaxContBytes);
            std::vector<uint8_t> cont(size_t((readLen + kSector - 1) / kSector * kSector));
            if (!readAt(partOffset(g_vol.partitions[part], lb), cont.data(), cont.size()))
                continue;
            auto sub = parseAllocationDescriptors(cont.data(), size_t(readLen), longAd, depth + 1);
            out.insert(out.end(), sub.begin(), sub.end());
        } else if (type == 0 || type == 1) {
            if (elen == 0)
                continue;
            if (part >= g_vol.partitions.size() || !g_vol.partitions[part].valid)
                continue;
            out.push_back(Extent{type, elen, lb, part});
        }
    }
    return out;
}

void appendUtf8(std::string &out, uint32_t cp)
{
    if (cp <= 0x7f) {
        out.push_back(char(cp));
    } else if (cp <= 0x7ff) {
        out.push_back(char(0xc0 | (cp >> 6)));
        out.push_back(char(0x80 | (cp & 0x3f)));
    } else if (cp <= 0xffff) {
        out.push_back(char(0xe0 | (cp >> 12)));
        out.push_back(char(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back(char(0x80 | (cp & 0x3f)));
    } else if (cp <= 0x10ffff) {
        out.push_back(char(0xf0 | (cp >> 18)));
        out.push_back(char(0x80 | ((cp >> 12) & 0x3f)));
        out.push_back(char(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back(char(0x80 | (cp & 0x3f)));
    }
}

std::string decodeOstaName(const uint8_t *p, size_t len)
{
    std::string out;
    if (!p || len < 1)
        return out;
    const uint8_t comp = p[0];
    if (comp == 8) {
        for (size_t i = 1; i < len; ++i)
            appendUtf8(out, p[i]);
    } else if (comp == 16) {
        for (size_t i = 1; i + 1 < len; i += 2) {
            uint32_t cp = (uint32_t(p[i]) << 8) | p[i + 1];
            // pares sustitutos UTF-16BE
            if (cp >= 0xd800 && cp <= 0xdbff && i + 3 < len) {
                const uint32_t lo = (uint32_t(p[i + 2]) << 8) | p[i + 3];
                if (lo >= 0xdc00 && lo <= 0xdfff) {
                    cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
                    i += 2;
                }
            }
            if (cp != 0)
                appendUtf8(out, cp);
        }
    }
    return out;
}

bool validName(const std::string &name)
{
    if (name.empty() || name == "." || name == "..")
        return false;
    for (char c : name) {
        if (c == '/' || c == '\0')
            return false;
    }
    return true;
}

bool readFeBlock(uint16_t part, uint32_t lb, uint8_t *block, FileEntry *fe)
{
    if (part >= g_vol.partitions.size() || !g_vol.partitions[part].valid)
        return false;
    if (!readAt(partOffset(g_vol.partitions[part], lb), block, kSector))
        return false;
    *fe = parseFileEntry(block);
    return fe->valid;
}

bool buildDirectory(Node *dir, const FileEntry &fe, int depth)
{
    if (depth > kMaxDepth)
        return false;
    std::vector<Extent> exts = parseAllocationDescriptors(fe.ad, fe.lenAd, fe.longAd, 0);
    std::vector<uint8_t> data;
    for (const Extent &e : exts) {
        if (e.len == 0)
            continue;
        const uint64_t room = kMaxDirBytes > data.size() ? kMaxDirBytes - data.size() : 0;
        if (room == 0)
            break;
        const size_t chunk = size_t(std::min<uint64_t>(e.len, room));
        const size_t oldSize = data.size();
        data.resize(oldSize + chunk);
        if (e.type == 1) {
            std::memset(data.data() + oldSize, 0, chunk);
        } else if (!readAt(partOffset(g_vol.partitions[e.part], e.lb), data.data() + oldSize, chunk)) {
            data.resize(oldSize);
            break;
        }
    }

    size_t p = 0;
    uint8_t block[kSector];
    while (p + 38 <= data.size()) {
        if (tagId(data.data() + p) != 257) {
            //padding: saltar al siguiente bloque lógico si no hay más FIDs
            const size_t next = (p / kSector + 1) * kSector;
            if (next <= p || next >= data.size())
                break;
            p = next;
            continue;
        }
        const uint8_t fchar = data[p + 18];
        const uint8_t lfi = data[p + 19];
        const uint32_t icbLen = le32(data.data() + p + 20);
        const uint32_t icbLb = le32(data.data() + p + 24);
        const uint16_t icbPart = le16(data.data() + p + 28);
        const uint16_t liu = le16(data.data() + p + 36);
        const size_t nameOff = p + 38 + liu;
        if (nameOff + lfi > data.size())
            break;
        const std::string name = decodeOstaName(data.data() + nameOff, lfi);
        size_t total = 38 + size_t(liu) + size_t(lfi);
        total = (total + 3) & ~size_t(3);
        p += total;
        if (fchar & 0x08) // entrada ".." (padre)
            continue;
        if (!validName(name))
            continue;
        (void)icbLen;

        FileEntry cfe;
        if (!readFeBlock(icbPart, icbLb, block, &cfe))
            continue;
        auto child = std::make_unique<Node>();
        child->name = name;
        child->parent = dir;
        child->ino = g_vol.nextIno++;
        child->mtime = cfe.mtime;
        child->isDir = (cfe.fileType == 4) || ((fchar & 0x02) != 0);
        if (child->isDir) {
            buildDirectory(child.get(), cfe, depth + 1);
        } else {
            child->size = cfe.infoLen;
            child->extents = parseAllocationDescriptors(cfe.ad, cfe.lenAd, cfe.longAd, 0);
        }
        dir->children.push_back(std::move(child));
    }
    std::sort(dir->children.begin(), dir->children.end(), [](const std::unique_ptr<Node> &a, const std::unique_ptr<Node> &b) {
        return a->name < b->name;
    });
    return true;
}

bool loadVolume(const char *imagePath)
{
    g_vol.fd = ::open(imagePath, O_RDONLY | O_CLOEXEC);
    if (g_vol.fd < 0) {
        std::fprintf(stderr, "archivos-udffuse: no se pudo abrir %s: %s\n", imagePath, std::strerror(errno));
        return false;
    }
    struct stat st {};
    if (::fstat(g_vol.fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        std::fprintf(stderr, "archivos-udffuse: no es un archivo regular: %s\n", imagePath);
        return false;
    }
    g_vol.imageSize = uint64_t(st.st_size);

    uint8_t anchor[kSector];
    if (!readAt(256ULL * kSector, anchor, kSector) || tagId(anchor) != 2) {
        std::fprintf(stderr, "archivos-udffuse: no se encontró Anchor Volume Descriptor en el sector 256\n");
        return false;
    }
    const uint32_t vdsLen = le32(anchor + 16);
    const uint32_t vdsLoc = le32(anchor + 20);
    if (vdsLen == 0 || vdsLen > 64 * 1024 * 1024) {
        std::fprintf(stderr, "archivos-udffuse: secuencia de descriptores inválida\n");
        return false;
    }
    std::vector<uint8_t> vds(vdsLen);
    if (!readAt(uint64_t(vdsLoc) * kSector, vds.data(), vdsLen)) {
        std::fprintf(stderr, "archivos-udffuse: no se pudo leer la secuencia de descriptores\n");
        return false;
    }

    bool haveLvd = false;
    uint32_t lvdBlockSize = kSector;
    uint32_t fsdLen = 0;
    uint32_t fsdLb = 0;
    uint16_t fsdPart = 0;
    for (size_t off = 0; off + kSector <= vds.size(); off += kSector) {
        const uint8_t *d = vds.data() + off;
        const uint16_t id = tagId(d);
        if (id == 5) { // Partition Descriptor
            const uint16_t pnum = le16(d + 22);
            const uint32_t start = le32(d + 188);
            const uint32_t len = le32(d + 192);
            if (pnum < 64) {
                if (g_vol.partitions.size() <= pnum)
                    g_vol.partitions.resize(pnum + 1);
                g_vol.partitions[pnum] = Partition{true, start, len};
            }
        } else if (id == 6) { // Logical Volume Descriptor
            lvdBlockSize = le32(d + 212);
            fsdLen = le32(d + 248);
            fsdLb = le32(d + 252);
            fsdPart = le16(d + 256);
            haveLvd = true;
        } else if (id == 8) { // Terminating Descriptor
            break;
        }
    }
    if (!haveLvd || fsdLen == 0 || g_vol.partitions.empty()) {
        std::fprintf(stderr, "archivos-udffuse: UDF sin Logical Volume Descriptor o Partition Descriptor\n");
        return false;
    }
    if (lvdBlockSize != kSector)
        g_vol.blockSize = lvdBlockSize; // normalmente 2048; los offsets sectoriales siguen en 2048
    if (fsdPart >= g_vol.partitions.size() || !g_vol.partitions[fsdPart].valid) {
        std::fprintf(stderr, "archivos-udffuse: partición UDF inválida\n");
        return false;
    }

    uint8_t fsd[kSector];
    if (!readAt(partOffset(g_vol.partitions[fsdPart], fsdLb), fsd, kSector) || tagId(fsd) != 256) {
        std::fprintf(stderr, "archivos-udffuse: no se encontró el File Set Descriptor\n");
        return false;
    }
    const uint32_t rootLen = le32(fsd + 400);
    const uint32_t rootLb = le32(fsd + 404);
    const uint16_t rootPart = le16(fsd + 408);
    (void)rootLen;

    uint8_t feBlock[kSector];
    FileEntry rootFe;
    if (!readFeBlock(rootPart, rootLb, feBlock, &rootFe) || !rootFe.valid || rootFe.fileType != 4) {
        std::fprintf(stderr, "archivos-udffuse: el root directory ICB no es un File Entry de directorio\n");
        return false;
    }
    g_vol.root.name = "";
    g_vol.root.isDir = true;
    g_vol.root.ino = g_vol.nextIno++;
    g_vol.root.parent = nullptr;
    g_vol.root.mtime = rootFe.mtime;
    if (!buildDirectory(&g_vol.root, rootFe, 0)) {
        std::fprintf(stderr, "archivos-udffuse: no se pudo leer el directorio raíz\n");
        return false;
    }
    return true;
}

Node *findNode(const char *path)
{
    if (!path || path[0] != '/')
        return nullptr;
    Node *cur = &g_vol.root;
    const char *p = path + 1;
    while (*p) {
        const char *slash = std::strchr(p, '/');
        const size_t len = slash ? size_t(slash - p) : std::strlen(p);
        if (len == 0) {
            if (!slash)
                break;
            p = slash + 1;
            continue;
        }
        if (!cur->isDir)
            return nullptr;
        const std::string comp(p, len);
        Node *next = nullptr;
        for (const auto &c : cur->children) {
            if (c->name == comp) {
                next = c.get();
                break;
            }
        }
        if (!next)
            return nullptr;
        cur = next;
        if (!slash)
            return cur;
        p = slash + 1;
        if (*p == '\0')
            return cur->isDir ? cur : nullptr;
    }
    return cur;
}

void fillStat(const Node *n, struct stat *st)
{
    std::memset(st, 0, sizeof(*st));
    st->st_ino = n->ino;
    st->st_mode = n->isDir ? (S_IFDIR | 0555) : (S_IFREG | 0444);
    st->st_nlink = n->isDir ? 2 : 1;
    st->st_uid = ::getuid();
    st->st_gid = ::getgid();
    st->st_size = n->isDir ? 4096 : off_t(n->size);
    st->st_blksize = 4096;
    st->st_blocks = (st->st_size + 511) / 512;
    st->st_mtim.tv_sec = n->mtime;
    st->st_atim = st->st_mtim;
    st->st_ctim = st->st_mtim;
}

int op_getattr(const char *path, struct stat *st, struct fuse_file_info *)
{
    Node *n = findNode(path);
    if (!n)
        return -ENOENT;
    fillStat(n, st);
    return 0;
}

int op_readlink(const char *, char *, size_t)
{
    return -EINVAL;
}

int op_readdir(const char *path, void *buf, fuse_fill_dir_t filler, off_t, struct fuse_file_info *, enum fuse_readdir_flags)
{
    Node *n = findNode(path);
    if (!n)
        return -ENOENT;
    if (!n->isDir)
        return -ENOTDIR;
    filler(buf, ".", nullptr, 0, fuse_fill_dir_flags(0));
    filler(buf, "..", nullptr, 0, fuse_fill_dir_flags(0));
    for (const auto &c : n->children) {
        struct stat st;
        fillStat(c.get(), &st);
        if (filler(buf, c->name.c_str(), &st, 0, fuse_fill_dir_flags(0)) != 0)
            break;
    }
    return 0;
}

int op_open(const char *path, struct fuse_file_info *fi)
{
    if ((fi->flags & O_ACCMODE) != O_RDONLY)
        return -EROFS;
    Node *n = findNode(path);
    if (!n)
        return -ENOENT;
    if (n->isDir)
        return -EISDIR;
    return 0;
}

int op_read(const char *path, char *buf, size_t size, off_t offset, struct fuse_file_info *)
{
    Node *n = findNode(path);
    if (!n)
        return -ENOENT;
    if (n->isDir)
        return -EISDIR;
    if (offset < 0)
        return -EINVAL;
    const uint64_t pos0 = uint64_t(offset);
    if (pos0 >= n->size || size == 0)
        return 0;
    const uint64_t want = std::min<uint64_t>(size, n->size - pos0);
    uint64_t done = 0;
    uint64_t pos = pos0;
    uint64_t extStart = 0;
    for (const Extent &e : n->extents) {
        if (done >= want)
            break;
        const uint64_t extEnd = extStart + e.len;
        if (pos >= extEnd) {
            extStart = extEnd;
            continue;
        }
        const uint64_t inExt = pos - extStart;
        const uint64_t chunk = std::min<uint64_t>(uint64_t(e.len) - inExt, want - done);
        if (chunk == 0) {
            extStart = extEnd;
            continue;
        }
        if (e.type == 1) {
            std::memset(buf + done, 0, size_t(chunk));
        } else {
            if (e.part >= g_vol.partitions.size() || !g_vol.partitions[e.part].valid)
                return done > 0 ? int(done) : -EIO;
            const uint64_t off = partOffset(g_vol.partitions[e.part], e.lb) + inExt;
            if (!preadAll(g_vol.fd, buf + done, chunk, off))
                return done > 0 ? int(done) : -EIO;
        }
        done += chunk;
        pos += chunk;
        extStart = extEnd;
    }
    return int(done);
}

int op_statfs(const char *, struct statvfs *st)
{
    std::memset(st, 0, sizeof(*st));
    st->f_bsize = g_vol.blockSize;
    st->f_frsize = g_vol.blockSize;
    uint64_t totalBlocks = 0;
    if (!g_vol.partitions.empty() && g_vol.partitions[0].valid)
        totalBlocks = g_vol.partitions[0].lengthSectors;
    st->f_blocks = totalBlocks;
    st->f_bfree = 0;
    st->f_bavail = 0;
    st->f_files = 1;
    st->f_ffree = 0;
    st->f_namemax = 255;
    return 0;
}

struct fuse_operations g_ops = {};

} // namespace

int main(int argc, char **argv)
{
    if (argc < 3) {
        std::fprintf(stderr, "Uso: %s <imagen> <punto-de-montaje> [opciones FUSE]\n", argv[0]);
        return 2;
    }
    const char *imagePath = argv[1];
    if (!loadVolume(imagePath))
        return 1;

    g_ops.getattr = op_getattr;
    g_ops.readlink = op_readlink;
    g_ops.readdir = op_readdir;
    g_ops.open = op_open;
    g_ops.read = op_read;
    g_ops.statfs = op_statfs;

    // Argumentos para fuse_main: argv0, punto de montaje, opciones fijas de
    // solo lectura + cualquier opción extra pasada por el llamador.
    std::vector<std::string> storage;
    storage.push_back(argv[0]);
    storage.push_back(argv[2]);
    storage.push_back("-o");
    storage.push_back("ro,subtype=archivos-udf,fsname=archivos-udf");
    for (int i = 3; i < argc; ++i)
        storage.push_back(argv[i]);
    std::vector<char *> fargv;
    fargv.reserve(storage.size() + 1);
    for (std::string &s : storage)
        fargv.push_back(s.data());
    fargv.push_back(nullptr);

    const int rc = fuse_main(int(fargv.size()) - 1, fargv.data(), &g_ops, nullptr);
    if (g_vol.fd >= 0)
        ::close(g_vol.fd);
    return rc;
}
