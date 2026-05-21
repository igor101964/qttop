// qttop.cpp — QttTop: system performance monitor | Art2Dec SoftLab 2026
// pkg-config:  Qt6Widgets Qt6Core Qt6Gui
// Libraries:   -lm
// Compile:     g++ -std=c++17 -O2 -Wall $(pkg-config --cflags Qt6Widgets Qt6Core Qt6Gui)
//              qttop.cpp $(pkg-config --libs Qt6Widgets Qt6Core Qt6Gui) -lm -o qttop

#include <QApplication>
#include <QMainWindow>
#include <QWidget>
#include <QPainter>
#include <QTimer>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QDialog>
#include <QDialogButtonBox>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QFont>
#include <QFontMetrics>
#include <QString>
#include <QDateTime>
#include <QScrollArea>

#include <cmath>
#include <vector>
#include <string>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <map>
#include <dirent.h>
#include <sys/statvfs.h>
#include <pwd.h>
#include <unistd.h>
#include <climits>
#include <QPainterPath>

static bool g_dark_mode = true;  /* declared before all classes */

/* ══════════════════════════════════════════════════
   HARDWARE — detected once at startup
   ══════════════════════════════════════════════════ */
struct HwInfo {
    std::string cpu_model;
    int         cpu_cores = 0;
    long long   mem_total = 0;   // bytes
    std::string gpu_model;
    std::string disk_name;
    long long   disk_size = 0;   // bytes
    std::string net_iface;
    bool        gpu_found = false;
};

static HwInfo detect_hw() {
    HwInfo hw;

    /* CPU model */
    std::ifstream cpuf("/proc/cpuinfo");
    std::string line;
    int cores = 0;
    while (std::getline(cpuf, line)) {
        if (line.find("model name") != std::string::npos && hw.cpu_model.empty()) {
            auto pos = line.find(':');
            if (pos != std::string::npos) {
                hw.cpu_model = line.substr(pos+2);
                // strip extra tokens
                for (auto &rep : std::vector<std::pair<std::string,std::string>>{
                        {"(R)",""},{"(TM)",""},{"CPU ",""},{"  "," "}})
                    while (hw.cpu_model.find(rep.first) != std::string::npos)
                        hw.cpu_model.replace(hw.cpu_model.find(rep.first),
                                             rep.first.size(), rep.second);
                // trim at clock speed marker '@'
                auto at = hw.cpu_model.find(" @");
                if (at != std::string::npos) hw.cpu_model = hw.cpu_model.substr(0, at);
                while (!hw.cpu_model.empty() && hw.cpu_model.back()==' ')
                    hw.cpu_model.pop_back();
            }
        }
        if (line.find("processor") != std::string::npos) cores++;
    }
    hw.cpu_cores = cores;

    /* RAM */
    std::ifstream mf("/proc/meminfo");
    while (std::getline(mf, line)) {
        long long v; char u[8];
        if (sscanf(line.c_str(), "MemTotal: %lld %s", &v, u)==2)
            hw.mem_total = v * 1024;
    }

    /* GPU — try multiple sources */
    // 1. NVIDIA
    FILE *nv = popen("nvidia-smi --query-gpu=name --format=csv,noheader,nounits 2>/dev/null", "r");
    if (nv) {
        char buf[256]="";
        if (fgets(buf, sizeof(buf), nv) && strlen(buf) > 2) {
            hw.gpu_model = buf;
            while (!hw.gpu_model.empty() &&
                   (hw.gpu_model.back()=='\n'||hw.gpu_model.back()==' '))
                hw.gpu_model.pop_back();
            hw.gpu_found = true;
        }
        pclose(nv);
    }
    // 2. Raspberry Pi VideoCore
    if (!hw.gpu_found) {
        std::ifstream vcf("/sys/devices/platform/gpu/of_node/compatible");
        std::string vc_id;
        if (std::getline(vcf, vc_id) && !vc_id.empty()) {
            if (vc_id.find("bcm2711") != std::string::npos)
                hw.gpu_model = "VideoCore V (BCM2711)";
            else if (vc_id.find("bcm2837") != std::string::npos)
                hw.gpu_model = "VideoCore IV (BCM2837)";
            else if (vc_id.find("bcm2835") != std::string::npos)
                hw.gpu_model = "VideoCore IV (BCM2835)";
            else
                hw.gpu_model = "VideoCore (" + vc_id + ")";
            hw.gpu_found = true;
        }
    }
    // 3. AMD / Intel via sysfs
    if (!hw.gpu_found) {
        for (int i = 0; i < 4 && !hw.gpu_found; i++) {
            std::string vp = "/sys/class/drm/card" + std::to_string(i) + "/device/vendor";
            std::string np = "/sys/class/drm/card" + std::to_string(i) + "/device/uevent";
            std::ifstream uf(np);
            std::string ul;
            while (std::getline(uf, ul)) {
                if (ul.find("DRIVER=") != std::string::npos) {
                    std::string drv = ul.substr(ul.find('=')+1);
                    // try lspci for GPU name
                    std::string cmd = "lspci 2>/dev/null | grep -i vga | head -1";
                    FILE *lp = popen(cmd.c_str(), "r");
                    if (lp) {
                        char buf[256]="";
                        if (fgets(buf, sizeof(buf), lp)) {
                            std::string s(buf);
                            auto col = s.find(':');
                            if (col != std::string::npos) {
                                col = s.find(':', col+1);
                                if (col != std::string::npos) {
                                    hw.gpu_model = s.substr(col+2);
                                    while (!hw.gpu_model.empty() &&
                                           (hw.gpu_model.back()=='\n'||hw.gpu_model.back()==' '))
                                        hw.gpu_model.pop_back();
                                    hw.gpu_found = true;
                                }
                            }
                        }
                        pclose(lp);
                    }
                    break;
                }
            }
        }
    }

    /* Disk — first physical device (including SD card on RPI) */
    DIR *bd = opendir("/sys/block");
    if (bd) {
        struct dirent *de;
        std::string best_name;
        long long   best_size = 0;
        int         best_prio = 99;
        while ((de = readdir(bd))) {
            std::string n(de->d_name);
            if (n=="." || n=="..") continue;
            int prio = 99;
            /* priority order: nvme > sda > mmcblk > vda */
            if (n.find("nvme")!=std::string::npos && n.find('p')==std::string::npos) prio=0;
            else if (n.size()==3 && n[0]=='s' && n[1]=='d') prio=1;
            else if (n.find("mmcblk")!=std::string::npos &&
                     n.find('p')==std::string::npos) prio=2;  /* SD card / eMMC */
            else if (n.size()==3 && n[0]=='v' && n[1]=='d') prio=3;
            else continue;
            std::string sp = "/sys/block/" + n + "/size";
            std::ifstream sf(sp);
            long long sectors=0; sf >> sectors;
            if (prio < best_prio || (prio==best_prio && sectors>best_size)) {
                best_prio = prio;
                best_name = n;
                best_size = sectors;
            }
        }
        closedir(bd);
        hw.disk_name = best_name;
        hw.disk_size = best_size * 512;
    }

    /* Network — first non-lo interface */
    std::ifstream nf("/proc/net/dev");
    std::getline(nf, line); std::getline(nf, line);
    while (std::getline(nf, line)) {
        char iface[64];
        if (sscanf(line.c_str(), " %63[^:]:", iface)==1) {
            std::string s(iface);
            if (s != "lo") { hw.net_iface = s; break; }
        }
    }

    return hw;
}

/* GPU load — called every second */
static int read_gpu_percent() {
    // 1. NVIDIA
    FILE *f = popen("nvidia-smi --query-gpu=utilization.gpu "
                    "--format=csv,noheader,nounits 2>/dev/null", "r");
    if (f) {
        int v = -1;
        if (fscanf(f, "%d", &v) == 1 && v >= 0) { pclose(f); return v; }
        pclose(f);
    }
    // 2. AMD
    for (int i = 0; i < 4; i++) {
        std::string p = "/sys/class/drm/card" + std::to_string(i) +
                        "/device/gpu_busy_percent";
        std::ifstream sf(p);
        int v; if (sf >> v) return v;
    }
    // 3. Intel — frequency as % of max
    for (int i = 0; i < 4; i++) {
        std::string base = "/sys/class/drm/card" + std::to_string(i);
        std::ifstream c(base + "/gt_cur_freq_mhz");
        std::ifstream m(base + "/gt_max_freq_mhz");
        int cv, mv;
        if ((c >> cv) && (m >> mv) && mv > 0) return cv * 100 / mv;
    }
    // 4. Raspberry Pi — VideoCore via vcgencmd
    {
        FILE *vc = popen("vcgencmd measure_clock v3d 2>/dev/null", "r");
        if (vc) {
            long freq = 0;
            int parsed = fscanf(vc, "frequency(46)=%ld", &freq);
            pclose(vc);
            if (parsed == 1 && freq > 0) {
                long max_freq = 500000000; /* default Pi4 */
                FILE *vm = popen("vcgencmd get_config v3d_freq 2>/dev/null", "r");
                if (vm) {
                    int mhz = 0;
                    if (fscanf(vm, "v3d_freq=%d", &mhz) == 1 && mhz > 0)
                        max_freq = (long)mhz * 1000000;
                    pclose(vm);
                }
                /* if v3d_freq not set explicitly — read current max */
                if (max_freq == 500000000) {
                    FILE *vm2 = popen("vcgencmd measure_clock v3d_max 2>/dev/null", "r");
                    if (vm2) {
                        long mf=0;
                        if (fscanf(vm2,"frequency(46)=%ld",&mf)==1 && mf>0)
                            max_freq = mf;
                        pclose(vm2);
                    }
                }
                int pct = (int)((float)freq / max_freq * 100.0f);
                return pct > 100 ? 100 : (pct < 0 ? 0 : pct);
            }
        }
    }
    return -1;
}

static QString fmt_size(long long bytes) {
    if (bytes <= 0) return "?";
    double gb = (double)bytes / (1024.0*1024*1024);
    if (gb >= 1.0) return QString::number((int)round(gb)) + " GB";
    return QString::number((int)(bytes/1024/1024)) + " MB";
}


/* ══════════════════════════════════════════
   COLORS
   ══════════════════════════════════════════ */
static QColor C_BG        {13,  17,  23};   /* background */
static QColor C_BG2       {22,  27,  34};   /* cards */
static QColor C_BORDER    {48,  54,  61};   /* borders */
static QColor C_TEXT      {201, 209, 217};  /* main text */
static QColor C_DIM       {110, 118, 129};  /* dim text */
static QColor C_CPU       {56,  139, 253};  /* blue — CPU */
static QColor C_RAM       {63,  185, 80};   /* green — RAM */
static QColor C_CACHE     {88,  166, 255};  /* light blue — cache */
static QColor C_SWAP      {255, 166, 0};    /* orange — swap */
static QColor C_DISK_R    {255, 123, 114};  /* red — disk read */
static QColor C_DISK_W    {255, 166, 0};    /* orange — disk write */
static QColor C_NET_RX    {138, 101, 255};  /* purple — net rx */
static QColor C_NET_TX    {240, 136, 62};   /* orange — net tx */
static QColor C_HIGH      {255, 80,  80};   /* high load */
static QColor C_MED       {255, 200, 50};   /* medium load */
static QColor C_LOW       {63,  185, 80};   /* low load */

/* ══════════════════════════════════════════
   /proc PARSERS
   ══════════════════════════════════════════ */
struct CpuStat {
    long long user, nice, system, idle, iowait, irq, softirq, steal;
    long long total() const { return user+nice+system+idle+iowait+irq+softirq+steal; }
    long long busy()  const { return user+nice+system+irq+softirq+steal; }
};

static std::vector<CpuStat> read_cpu_stats() {
    std::vector<CpuStat> stats;
    std::ifstream f("/proc/stat");
    std::string line;
    while (std::getline(f, line)) {
        if (line.substr(0,3) != "cpu") break;
        if (line[3] == ' ') continue; // skip aggregate line
        CpuStat s{};
        sscanf(line.c_str(), "%*s %lld %lld %lld %lld %lld %lld %lld %lld",
               &s.user, &s.nice, &s.system, &s.idle,
               &s.iowait, &s.irq, &s.softirq, &s.steal);
        stats.push_back(s);
    }
    // no per-core entries found — fall back to aggregate
    if (stats.empty()) {
        f.clear(); f.seekg(0);
        std::getline(f, line);
        CpuStat s{};
        sscanf(line.c_str(), "%*s %lld %lld %lld %lld %lld %lld %lld %lld",
               &s.user, &s.nice, &s.system, &s.idle,
               &s.iowait, &s.irq, &s.softirq, &s.steal);
        stats.push_back(s);
    }
    return stats;
}

static CpuStat read_cpu_total() {
    std::ifstream f("/proc/stat");
    std::string line;
    std::getline(f, line);
    CpuStat s{};
    sscanf(line.c_str(), "%*s %lld %lld %lld %lld %lld %lld %lld %lld",
           &s.user, &s.nice, &s.system, &s.idle,
           &s.iowait, &s.irq, &s.softirq, &s.steal);
    return s;
}

struct MemInfo {
    long long total, free, available, buffers, cached, swap_total, swap_free;
    long long used()       const { return total - available; }
    long long swap_used()  const { return swap_total - swap_free; }
};

static MemInfo read_meminfo() {
    MemInfo m{};
    std::ifstream f("/proc/meminfo");
    std::string line;
    while (std::getline(f, line)) {
        long long val; char unit[8];
        if      (sscanf(line.c_str(), "MemTotal: %lld %s",     &val, unit)==2) m.total       = val*1024;
        else if (sscanf(line.c_str(), "MemFree: %lld %s",      &val, unit)==2) m.free        = val*1024;
        else if (sscanf(line.c_str(), "MemAvailable: %lld %s", &val, unit)==2) m.available   = val*1024;
        else if (sscanf(line.c_str(), "Buffers: %lld %s",      &val, unit)==2) m.buffers     = val*1024;
        else if (sscanf(line.c_str(), "Cached: %lld %s",       &val, unit)==2) m.cached      = val*1024;
        else if (sscanf(line.c_str(), "SwapTotal: %lld %s",    &val, unit)==2) m.swap_total  = val*1024;
        else if (sscanf(line.c_str(), "SwapFree: %lld %s",     &val, unit)==2) m.swap_free   = val*1024;
    }
    return m;
}

struct NetStat { long long rx, tx; };
static NetStat read_net() {
    NetStat n{};
    std::ifstream f("/proc/net/dev");
    std::string line;
    std::getline(f, line); std::getline(f, line); // skip headers
    while (std::getline(f, line)) {
        char iface[64]; long long rx,tx;
        long long d1,d2,d3,d4,d5,d6,d7;
        if (sscanf(line.c_str(), " %63[^:]: %lld %lld %lld %lld %lld %lld %lld %lld %lld",
                   iface, &rx, &d1,&d2,&d3,&d4,&d5,&d6,&d7, &tx) >= 10) {
            std::string s(iface);
            if (s != "lo") { n.rx += rx; n.tx += tx; }
        }
    }
    return n;
}

struct DiskStat { long long reads, writes; }; // in sectors
static DiskStat read_disk() {
    DiskStat d{};
    std::ifstream f("/proc/diskstats");
    std::string line;
    while (std::getline(f, line)) {
        int major, minor; char name[64];
        long long rd, wr;
        long long d1,d2,d3,d4,d5,d6,d7,d8,d9;
        if (sscanf(line.c_str(),
                   " %d %d %s %lld %lld %lld %lld %lld %lld %lld %lld %lld %lld %lld",
                   &major, &minor, name,
                   &d1, &d2, &rd, &d3, &d4, &d5, &wr, &d6, &d7, &d8, &d9) >= 10) {
            // physical disks only (sda, nvme0n1, vda, mmcblk...)
            std::string n(name);
            bool is_disk = (n.size()==3 && n[0]=='s' && n[1]=='d' && isalpha(n[2]))
                        || (n.find("nvme")!=std::string::npos && n.find('p')==std::string::npos)
                        || (n.size()==3 && n[0]=='v' && n[1]=='d' && isalpha(n[2]))
                        || (n.find("mmcblk")!=std::string::npos && n.find('p')==std::string::npos);
            if (is_disk) { d.reads += rd; d.writes += wr; }
        }
    }
    return d;
}

struct ProcInfo {
    int pid;
    std::string name, state, user;
    float cpu_pct, mem_pct;
    long long mem_kb, virt_kb;
    long long read_bytes, write_bytes;
    int threads, nice, priority, fd_count;
    long long start_time_s;  /* seconds since epoch */
};

static std::vector<ProcInfo> read_procs(long long total_mem_kb, float interval_s) {
    std::vector<ProcInfo> procs;
    static std::map<int,long long> prev_times;

    DIR *dir = opendir("/proc");
    if (!dir) return procs;

    long hz = sysconf(_SC_CLK_TCK);
    struct dirent *ent;
    while ((ent = readdir(dir))) {
        int pid = atoi(ent->d_name);
        if (pid <= 0) continue;

        std::string stat_path = "/proc/" + std::string(ent->d_name) + "/stat";
        std::string status_path = "/proc/" + std::string(ent->d_name) + "/status";

        std::ifstream sf(stat_path);
        if (!sf) continue;
        std::string sline; std::getline(sf, sline);

        // parse /proc/pid/stat
        char name[256]={}, state;
        long long utime, stime, cutime, cstime, rss;
        long long d1,d2,d3,d4,d5,d6,d7,d8,d9,d10,d11,d12,d13;
        int threads_val;
        sscanf(sline.c_str(),
               "%*d (%255[^)]) %c %lld %lld %lld %lld %lld %lld %lld %lld %lld %lld "
               "%lld %lld %lld %lld %d %lld %lld %lld %lld",
               name, &state,
               &d1,&d2,&d3,&d4,&d5,&d6,&d7,&d8,&d9,&d10,
               &utime, &stime, &cutime, &cstime,
               &threads_val, &d11, &d12, &d13, &rss);

        long long cur_time = utime + stime;
        float cpu_pct = 0;
        if (prev_times.count(pid)) {
            long long delta = cur_time - prev_times[pid];
            cpu_pct = (float)delta / hz / interval_s * 100.0f;
            if (cpu_pct < 0) cpu_pct = 0;
        }
        prev_times[pid] = cur_time;

        /* RSS + VIRT from /proc/pid/statm */
        long long mem_kb = 0, virt_kb = 0;
        {
            std::string statm_path = "/proc/" + std::string(ent->d_name) + "/statm";
            std::ifstream sm(statm_path);
            long long size_pages=0, rss_pages=0;
            if (sm >> size_pages >> rss_pages) {
                long page_kb = sysconf(_SC_PAGE_SIZE) / 1024;
                mem_kb  = rss_pages  * page_kb;
                virt_kb = size_pages * page_kb;
            }
        }
        float mem_pct = total_mem_kb > 0 ? (float)mem_kb / (float)total_mem_kb * 100.0f : 0;
        if (mem_pct > 100.0f) mem_pct = 100.0f;

        /* Priority, Nice, start_time from stat fields 18,19,22 */
        int priority_val=0, nice_val=0;
        long long starttime=0;
        {
            /* parse needed fields separately */
            const char *sp = sline.c_str();
            /* skip process name in parentheses */
            const char *after = strrchr(sp, ')');
            if (after) {
                after += 2; /* skip ") " */
                long long f3,f4,f5,f6,f7,f8,f9,f10,f11,f12,f13,f14,f15,f16;
                int pri,ni,thr2;
                long long f20,f21,stt;
                sscanf(after, "%*c %lld %lld %lld %lld %lld %lld %lld %lld %lld %lld "
                       "%lld %lld %lld %lld %d %d %d %lld %lld %lld",
                       &f3,&f4,&f5,&f6,&f7,&f8,&f9,&f10,&f11,&f12,
                       &f13,&f14,&f15,&f16,&pri,&ni,&thr2,&f20,&f21,&stt);
                priority_val = pri;
                nice_val     = ni;
                starttime    = stt;
            }
        }
        /* start_time in seconds since epoch */
        long long boot_time = 0;
        {
            static long long cached_boot = 0;
            if (cached_boot == 0) {
                std::ifstream bf("/proc/stat");
                std::string bl;
                while (std::getline(bf, bl))
                    if (bl.substr(0,6)=="btime ") { cached_boot=atoll(bl.c_str()+6); break; }
            }
            boot_time = cached_boot;
        }
        long long start_sec = boot_time + starttime / hz;

        /* User from /proc/pid/status */
        std::string user_str = "?";
        {
            std::string status_path = "/proc/" + std::string(ent->d_name) + "/status";
            std::ifstream uf(status_path);
            std::string ul;
            while (std::getline(uf, ul)) {
                unsigned int uid=0;
                if (sscanf(ul.c_str(), "Uid: %u", &uid)==1) {
                    struct passwd *pw = getpwuid(uid);
                    if (pw) user_str = pw->pw_name;
                    else    user_str = std::to_string(uid);
                    break;
                }
            }
        }

        /* IO bytes from /proc/pid/io (requires root for other users' processes) */
        long long read_bytes=0, write_bytes=0;
        {
            std::string io_path = "/proc/" + std::string(ent->d_name) + "/io";
            std::ifstream iof(io_path);
            std::string il;
            while (std::getline(iof, il)) {
                long long v=0;
                if (sscanf(il.c_str(), "read_bytes: %lld",  &v)==1) read_bytes  = v;
                if (sscanf(il.c_str(), "write_bytes: %lld", &v)==1) write_bytes = v;
            }
        }

        /* open file descriptor count */
        int fd_count = 0;
        {
            std::string fd_path = "/proc/" + std::string(ent->d_name) + "/fd";
            DIR *fdd = opendir(fd_path.c_str());
            if (fdd) {
                struct dirent *fde;
                while ((fde=readdir(fdd))) fd_count++;
                fd_count = qMax(0, fd_count-2); /* subtract . and .. entries */
                closedir(fdd);
            }
        }

        ProcInfo pi;
        pi.pid         = pid;
        pi.name        = name;
        pi.state       = std::string(1, state);
        pi.user        = user_str;
        pi.cpu_pct     = cpu_pct;
        pi.mem_pct     = mem_pct;
        pi.mem_kb      = mem_kb;
        pi.virt_kb     = virt_kb;
        pi.read_bytes  = read_bytes;
        pi.write_bytes = write_bytes;
        pi.threads     = threads_val;
        pi.nice        = nice_val;
        pi.priority    = priority_val;
        pi.fd_count    = fd_count;
        pi.start_time_s= start_sec;
        procs.push_back(pi);
    }
    closedir(dir);

    std::sort(procs.begin(), procs.end(),
              [](const ProcInfo &a, const ProcInfo &b){ return a.cpu_pct > b.cpu_pct; });
    return procs;
}


static QString fmt_gb(long long bytes) {
    double gb = (double)bytes / (1024.0*1024*1024);
    return QString::number(gb, 'f', 1) + " GB";
}
static QString fmt_speed(long long bps) {
    if (bps < 1024) return QString("%1 B/s").arg(bps);
    if (bps < 1024*1024) return QString("%1 KB/s").arg(bps/1024);
    return QString("%1 MB/s").arg(bps/1024/1024);
}

/* ══════════════════════════════════════════
   CPU HISTOGRAM WIDGET
   ══════════════════════════════════════════ */
class CpuWidget : public QWidget {
    std::vector<float> cores;   // per-core load %
    float total_pct = 0;
    std::vector<float> history; // total CPU load history
    static const int HIST = 60;
public:
    CpuWidget(QWidget *p=nullptr) : QWidget(p) {
        setMinimumHeight(140);
        history.resize(HIST, 0);
    }
    void update_data(const std::vector<float> &c, float total) {
        cores = c;
        total_pct = total;
        history.erase(history.begin());
        history.push_back(total);
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        int W = width(), H = height();
        p.fillRect(rect(), C_BG2);

        // Title
        p.setFont(QFont("Monospace", 10, QFont::Bold));
        p.setPen(C_CPU);
        p.drawText(8, 18, "CPU");
        p.setFont(QFont("Monospace", 18, QFont::Bold));
        QColor col = total_pct > 80 ? C_HIGH : total_pct > 50 ? C_MED : C_LOW;
        p.setPen(col);
        p.drawText(W - 90, 22, QString("%1%").arg((int)total_pct));

        // History oscilloscope
        int hist_h = 50, hist_y = 30, hist_x = 60;
        int hist_w = W - hist_x - 8;
        p.setPen(C_BORDER);
        p.drawRect(hist_x, hist_y, hist_w, hist_h);
        // grid
        p.setPen(QPen(C_BORDER, 1, Qt::DotLine));
        for (int g : {25, 50, 75}) {
            int gy = hist_y + hist_h - hist_h * g / 100;
            p.drawLine(hist_x, gy, hist_x+hist_w, gy);
        }
        // graph line
        QPainterPath path;
        for (int i = 0; i < HIST; i++) {
            float x = hist_x + (float)i / (HIST-1) * hist_w;
            float y = hist_y + hist_h - history[i] / 100.0f * hist_h;
            if (i == 0) path.moveTo(x, y); else path.lineTo(x, y);
        }
        p.setPen(QPen(C_CPU, 1.5));
        p.drawPath(path);
        // gradient fill
        QPainterPath fill = path;
        fill.lineTo(hist_x + hist_w, hist_y + hist_h);
        fill.lineTo(hist_x, hist_y + hist_h);
        fill.closeSubpath();
        QLinearGradient grad(0, hist_y, 0, hist_y+hist_h);
        QColor _ct = C_CPU; _ct.setAlpha(100); grad.setColorAt(0, _ct);
        QColor _cb = C_CPU; _cb.setAlpha(8);  grad.setColorAt(1, _cb);
        p.fillPath(fill, grad);

        // Per-core bars
        if (cores.empty()) return;
        int bar_y = hist_y + hist_h + 10;
        int n = cores.size();
        int bar_w = (W - 16) / n - 2;
        for (int i = 0; i < n; i++) {
            int bx = 8 + i * (bar_w + 2);
            int bar_h_max = H - bar_y - 18;
            int bar_h_val = (int)(cores[i] / 100.0f * bar_h_max);
            // background
            p.fillRect(bx, bar_y, bar_w, bar_h_max, g_dark_mode ? QColor(30,37,46) : QColor(195,202,210));
            // bar
            QColor bc = cores[i] > 80 ? C_HIGH : cores[i] > 50 ? C_MED : C_CPU;
            p.fillRect(bx, bar_y + bar_h_max - bar_h_val, bar_w, bar_h_val, bc);
            // core number label
            p.setPen(C_TEXT);
            p.setFont(QFont("Monospace", 7));
            QString core_lbl = QString::number(i);
            int lbl_x = bx + (bar_w - QFontMetrics(QFont("Monospace",7))
                              .horizontalAdvance(core_lbl)) / 2;
            p.drawText(lbl_x, bar_y + bar_h_max + 12, core_lbl);
        }
    }
};

/* ══════════════════════════════════════════
   MEMORY WIDGET
   ══════════════════════════════════════════ */
class MemWidget : public QWidget {
    MemInfo mem{};
    std::vector<float> hist_ram, hist_swap;
    static const int HIST = 60;
public:
    MemWidget(QWidget *p=nullptr) : QWidget(p) {
        setMinimumHeight(110);
        hist_ram.resize(HIST,0); hist_swap.resize(HIST,0);
    }
    void update_data(const MemInfo &m) {
        mem = m;
        float ram_pct = mem.total > 0 ? (float)mem.used() / mem.total * 100 : 0;
        float swap_pct = mem.swap_total > 0 ? (float)mem.swap_used() / mem.swap_total * 100 : 0;
        hist_ram.erase(hist_ram.begin());   hist_ram.push_back(ram_pct);
        hist_swap.erase(hist_swap.begin()); hist_swap.push_back(swap_pct);
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        int W = width();
        p.fillRect(rect(), C_BG2);

        p.setFont(QFont("Monospace", 10, QFont::Bold));
        p.setPen(C_RAM);
        p.drawText(8, 18, "MEM");

        // Summary numbers
        float ram_pct = mem.total > 0 ? (float)mem.used() / mem.total * 100 : 0;
        p.setFont(QFont("Monospace", 10));
        p.setPen(C_TEXT);
        p.drawText(60, 18, QString("RAM: %1 / %2  (%3%)")
                   .arg(fmt_gb(mem.used()))
                   .arg(fmt_gb(mem.total))
                   .arg((int)ram_pct));

        // RAM bar
        int bar_x=8, bar_y=26, bar_h=18, bar_w=W-16;
        p.fillRect(bar_x, bar_y, bar_w, bar_h, g_dark_mode ? QColor(30,37,46) : QColor(195,202,210));

        long long used_only = mem.used() - mem.buffers - mem.cached;
        if (used_only < 0) used_only = 0;
        int w_used   = mem.total > 0 ? (int)((float)used_only        / mem.total * bar_w) : 0;
        int w_buf    = mem.total > 0 ? (int)((float)mem.buffers      / mem.total * bar_w) : 0;
        int w_cache  = mem.total > 0 ? (int)((float)mem.cached       / mem.total * bar_w) : 0;
        p.fillRect(bar_x,              bar_y, w_used,  bar_h, C_RAM);
        p.fillRect(bar_x+w_used,       bar_y, w_buf,   bar_h, C_CPU);
        p.fillRect(bar_x+w_used+w_buf, bar_y, w_cache, bar_h, C_CACHE);
        p.setPen(C_BORDER); p.drawRect(bar_x, bar_y, bar_w, bar_h);

        // Legend
        p.setFont(QFont("Monospace", 8));
        int lx = 8;
        auto legend = [&](QColor c, QString label) {
            p.fillRect(lx, bar_y+bar_h+6, 10, 10, c);
            p.setPen(C_DIM); p.drawText(lx+13, bar_y+bar_h+15, label);
            lx += QFontMetrics(p.font()).horizontalAdvance(label) + 26;
        };
        legend(C_RAM,   "Used " + fmt_gb(used_only));
        legend(C_CPU,   "Buf "  + fmt_gb(mem.buffers));
        legend(C_CACHE, "Cache "+ fmt_gb(mem.cached));
        p.setPen(C_DIM);
        p.drawText(lx, bar_y+bar_h+15, "Free " + fmt_gb(mem.free));

        // Swap bar
        if (mem.swap_total > 0) {
            int sy = bar_y + bar_h + 26;
            float swap_pct2 = (float)mem.swap_used() / mem.swap_total * 100;
            p.setFont(QFont("Monospace", 9));
            p.setPen(C_SWAP);
            p.drawText(8, sy+12, QString("SWP: %1 / %2  (%3%)")
                       .arg(fmt_gb(mem.swap_used()))
                       .arg(fmt_gb(mem.swap_total))
                       .arg((int)swap_pct2));
            int sw = (int)(swap_pct2 / 100.0f * bar_w);
            p.fillRect(bar_x, sy+16, bar_w, 8, QColor(30,37,46));
            p.fillRect(bar_x, sy+16, sw,    8, C_SWAP);
            p.setPen(C_BORDER); p.drawRect(bar_x, sy+16, bar_w, 8);
        }
        (void)hist_ram; (void)hist_swap;
    }
};

/* ══════════════════════════════════════════
   DISK + NETWORK WIDGET (oscilloscopes)
   ══════════════════════════════════════════ */

/* ══════════════════════════════════════════════════
   HARDWARE BAR + GPU
   ══════════════════════════════════════════════════ */
class HwBarWidget : public QWidget {
    HwInfo hw;
    int    gpu_pct = -1;
    std::vector<float> gpu_hist;
    static const int HIST = 60;
public:
    HwBarWidget(const HwInfo &h, QWidget *p=nullptr) : QWidget(p), hw(h) {
        setFixedHeight(52);
        gpu_hist.resize(HIST, 0);
    }
    void update_gpu(int pct) {
        gpu_pct = pct;
        if (pct >= 0) { gpu_hist.erase(gpu_hist.begin()); gpu_hist.push_back((float)pct); }
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        int W = width();
        p.fillRect(rect(), C_BG2);
        p.setPen(C_BORDER);
        p.drawLine(0,0,W,0); p.drawLine(0,height()-1,W,height()-1);

        auto section = [&](int x, QColor col, const QString &lbl, const QString &val, int row) {
            int y = row==0 ? 16 : 32;
            p.setFont(QFont("Monospace",8,QFont::Bold)); p.setPen(col);
            p.drawText(x, y, lbl);
            p.setFont(QFont("Monospace",8)); p.setPen(C_TEXT);
            p.drawText(x + QFontMetrics(QFont("Monospace",8,QFont::Bold))
                       .horizontalAdvance(lbl) + 4, y, val);
        };

        // CPU info
        QString cpu_str = QString::fromStdString(hw.cpu_model);
        if (cpu_str.length()>32) cpu_str=cpu_str.left(31)+"…";
        section(8, C_CPU, "CPU:", cpu_str + QString(" (%1t)").arg(hw.cpu_cores), 0);
        section(8, C_RAM, "MEM:", fmt_size(hw.mem_total), 1);

        // Disk + Net info
        int dx = W/4 + 20;
        QString disk_str = hw.disk_name.empty() ? "N/A" :
            QString::fromStdString(hw.disk_name)+" "+fmt_size(hw.disk_size);
        section(dx, C_DISK_R, "DISK:", disk_str, 0);
        section(dx, C_NET_RX, "NET:",  hw.net_iface.empty() ? "N/A" :
                QString::fromStdString(hw.net_iface), 1);

        // GPU info
        int gx = W/2 + 40;
        int gw = W - gx - 60;
        QString gpu_str = hw.gpu_model.empty() ? "N/A" :
            QString::fromStdString(hw.gpu_model);
        if (gpu_str.length()>32) gpu_str=gpu_str.left(31)+"…";
        section(gx, C_NET_TX, "GPU:", gpu_str, 0);

        if (gpu_pct >= 0 && gw > 20) {
            int gh=14, gy=32;
            p.fillRect(gx,gy,gw,gh, g_dark_mode?QColor(20,27,36):QColor(198,205,214));
            QPainterPath path;
            for (int i=0;i<HIST;i++) {
                float fx=gx+(float)i/(HIST-1)*gw;
                float fy=gy+gh-gpu_hist[i]/100.0f*gh;
                if(i==0)path.moveTo(fx,fy); else path.lineTo(fx,fy);
            }
            QPainterPath fill=path;
            fill.lineTo(gx+gw,gy+gh); fill.lineTo(gx,gy+gh); fill.closeSubpath();
            QLinearGradient grad(0,gy,0,gy+gh);
            QColor gt=C_NET_TX; gt.setAlpha(120);
            QColor gb=C_NET_TX; gb.setAlpha(10);
            grad.setColorAt(0,gt); grad.setColorAt(1,gb);
            p.fillPath(fill,grad);
            p.setPen(QPen(C_NET_TX,1.5)); p.drawPath(path);
            // % label
            QColor gc=gpu_pct>80?C_HIGH:gpu_pct>50?C_MED:C_LOW;
            p.setFont(QFont("Monospace",8,QFont::Bold)); p.setPen(gc);
            p.drawText(gx+gw+4,gy+12,QString("%1%").arg(gpu_pct));
        } else if (gpu_pct < 0) {
            p.setFont(QFont("Monospace",8)); p.setPen(C_DIM);
            p.drawText(gx, 32, "N/A");
        }
    }
};

class IoWidget : public QWidget {
    std::vector<long long> disk_r, disk_w, net_rx, net_tx;
    long long last_disk_r=0, last_disk_w=0, last_net_rx=0, last_net_tx=0;
    long long cur_disk_r=0, cur_disk_w=0, cur_net_rx=0, cur_net_tx=0;
    static const int HIST = 60;
    static const int SECTOR = 512;
public:
    IoWidget(QWidget *p=nullptr) : QWidget(p) {
        setMinimumHeight(110);
        disk_r.resize(HIST,0); disk_w.resize(HIST,0);
        net_rx.resize(HIST,0); net_tx.resize(HIST,0);
    }
    void update_data(const DiskStat &d, const NetStat &n, float interval_s) {
        long long dr = (d.reads  - last_disk_r) * SECTOR / interval_s;
        long long dw = (d.writes - last_disk_w) * SECTOR / interval_s;
        long long nr = (n.rx - last_net_rx) / interval_s;
        long long nw = (n.tx - last_net_tx) / interval_s;
        if (last_disk_r > 0) { disk_r.erase(disk_r.begin()); disk_r.push_back(qMax(0LL,dr)); }
        if (last_disk_w > 0) { disk_w.erase(disk_w.begin()); disk_w.push_back(qMax(0LL,dw)); }
        if (last_net_rx > 0) { net_rx.erase(net_rx.begin()); net_rx.push_back(qMax(0LL,nr)); }
        if (last_net_tx > 0) { net_tx.erase(net_tx.begin()); net_tx.push_back(qMax(0LL,nw)); }
        cur_disk_r=qMax(0LL,dr); cur_disk_w=qMax(0LL,dw);
        cur_net_rx=qMax(0LL,nr); cur_net_tx=qMax(0LL,nw);
        last_disk_r=d.reads; last_disk_w=d.writes;
        last_net_rx=n.rx;    last_net_tx=n.tx;
        update();
    }
    void draw_scope(QPainter &p, const std::vector<long long> &data,
                    const std::vector<long long> &data2,
                    QColor c1, QColor c2,
                    int x, int y, int w, int h,
                    const QString &label,
                    long long cur1, long long cur2) {
        p.fillRect(x, y, w, h, g_dark_mode ? QColor(20,27,36) : QColor(198,205,214));
        p.setPen(C_BORDER); p.drawRect(x,y,w,h);
        // grid
        p.setPen(QPen(C_BORDER, 1, Qt::DotLine));
        p.drawLine(x, y+h/2, x+w, y+h/2);

        long long mx = 1;
        for (auto v : data)  mx = qMax(mx, v);
        for (auto v : data2) mx = qMax(mx, v);

        auto draw_line = [&](const std::vector<long long> &d, QColor col) {
            if (d.empty()) return;
            QPainterPath path;
            for (int i = 0; i < (int)d.size(); i++) {
                float fx = x + (float)i / (d.size()-1) * w;
                float fy = y + h - (float)d[i] / mx * h;
                if (i==0) path.moveTo(fx,fy); else path.lineTo(fx,fy);
            }
            /* fill area under curve */
            QPainterPath fill = path;
            fill.lineTo(x + w, y + h);
            fill.lineTo(x,     y + h);
            fill.closeSubpath();
            QLinearGradient grad(0, y, 0, y + h);
            QColor top = col; top.setAlpha(100);
            QColor bot = col; bot.setAlpha(8);
            grad.setColorAt(0, top);
            grad.setColorAt(1, bot);
            p.fillPath(fill, grad);
            /* line on top of fill */
            p.setPen(QPen(col, 1.5));
            p.drawPath(path);
        };
        draw_line(data2, c2);   /* draw second line first — below first */
        draw_line(data,  c1);

        p.setFont(QFont("Monospace", 8, QFont::Bold));
        p.setPen(c1); p.drawText(x+4, y+12, label);
        p.setFont(QFont("Monospace", 8));
        p.setPen(c1); p.drawText(x+4, y+h-4, "↑" + fmt_speed(cur1));
        p.setPen(c2); p.drawText(x+w/2, y+h-4, "↓" + fmt_speed(cur2));
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        int W = width(), H = height();
        p.fillRect(rect(), C_BG2);
        int half = W/2 - 4;
        draw_scope(p, disk_r, disk_w, C_DISK_R, C_DISK_W,
                   4, 4, half, H-8, "DISK", cur_disk_r, cur_disk_w);
        draw_scope(p, net_rx, net_tx, C_NET_RX, C_NET_TX,
                   W/2+4, 4, half, H-8, "NET", cur_net_rx, cur_net_tx);
    }
};

/* ══════════════════════════════════════════
   PROCESS LIST WIDGET
   ══════════════════════════════════════════ */
/* Sort columns */
enum SortCol { SORT_CPU=0, SORT_MEM, SORT_PID, SORT_NAME, SORT_USER,
               SORT_VIRT, SORT_RD, SORT_WR, SORT_FD, SORT_NICE, SORT_START };

class ProcWidget : public QWidget {
    std::vector<ProcInfo> procs;
    SortCol sort_col   = SORT_CPU;
    int  scroll_offset = 0;
    bool show_all      = false;
    static const int ROW_H = 18;
    static const int HDR_H = 22;

    /* columns: x-position and header */
    struct Col { int x; int w; const char *hdr; SortCol sc; };
    std::vector<Col> cols = {
        {  6, 48, "PID",   SORT_PID   },
        { 55, 75, "USER",  SORT_USER  },
        {130, 40, "PRI",   SORT_NICE  },
        {172,130, "NAME",  SORT_NAME  },
        {304, 52, "CPU%",  SORT_CPU   },
        {358, 52, "MEM%",  SORT_MEM   },
        {412, 60, "VIRT",  SORT_VIRT  },
        {474, 60, "RD/s",  SORT_RD    },
        {536, 60, "WR/s",  SORT_WR    },
        {598, 36, "FD",    SORT_FD    },
        {636, 36, "S",     SORT_CPU   }, /* state — not sortable */
        {674, 80, "START", SORT_START },
    };

    int visible_rows() const { return (height() - HDR_H) / ROW_H; }
    int display_count() const {
        return show_all ? (int)procs.size()
                        : qMin((int)procs.size(), 15);
    }

public:
    ProcWidget(QWidget *p=nullptr) : QWidget(p) {
        setMinimumHeight(220);
    }

    void update_data(const std::vector<ProcInfo> &v) {
        procs = v;
        do_sort();
        int max_sc = qMax(0, display_count() - visible_rows());
        if (scroll_offset > max_sc) scroll_offset = max_sc;
        update();
    }

    void toggle_all() {
        show_all = !show_all;
        scroll_offset = 0;
        update();
    }

    bool is_show_all() const { return show_all; }

    void set_sort(SortCol sc) {
        sort_col = sc; scroll_offset = 0; do_sort(); update();
    }

    /* for Sort CPU / Sort MEM buttons */
    void set_sort_cpu(bool by_cpu) { set_sort(by_cpu ? SORT_CPU : SORT_MEM); }

private:
    void do_sort() {
        std::sort(procs.begin(), procs.end(), [&](const ProcInfo &a, const ProcInfo &b){
            switch(sort_col) {
                case SORT_CPU:   return a.cpu_pct     > b.cpu_pct;
                case SORT_MEM:   return a.mem_pct     > b.mem_pct;
                case SORT_PID:   return a.pid         < b.pid;
                case SORT_NAME:  return a.name        < b.name;
                case SORT_USER:  return a.user        < b.user;
                case SORT_VIRT:  return a.virt_kb     > b.virt_kb;
                case SORT_RD:    return a.read_bytes  > b.read_bytes;
                case SORT_WR:    return a.write_bytes > b.write_bytes;
                case SORT_FD:    return a.fd_count    > b.fd_count;
                case SORT_NICE:  return a.priority    < b.priority;
                case SORT_START: return a.start_time_s< b.start_time_s;
                default:         return a.cpu_pct     > b.cpu_pct;
            }
        });
    }

    static QString fmt_kb(long long kb) {
        if (kb < 1024)      return QString::number(kb) + "K";
        if (kb < 1024*1024) return QString::number(kb/1024) + "M";
        return QString::number(kb/1024/1024) + "G";
    }
    static QString fmt_io(long long bytes) {
        if (bytes <= 0)          return "-";
        if (bytes < 1024)        return QString::number(bytes)+"B";
        if (bytes < 1024*1024)   return QString::number(bytes/1024)+"K";
        return QString::number(bytes/1024/1024)+"M";
    }
    static QString fmt_start(long long t) {
        if (t <= 0) return "?";
        QDateTime dt = QDateTime::fromSecsSinceEpoch(t);
        QDateTime now = QDateTime::currentDateTime();
        if (dt.daysTo(now) == 0) return dt.toString("hh:mm:ss");
        if (dt.daysTo(now) < 7)  return dt.toString("ddd hh:mm");
        return dt.toString("dd.MM.yy");
    }

protected:
    void wheelEvent(QWheelEvent *e) override {
        int delta = e->angleDelta().y() > 0 ? -3 : 3;
        int max_sc = qMax(0, display_count() - visible_rows());
        scroll_offset = qBound(0, scroll_offset + delta, max_sc);
        update();
    }

    void mousePressEvent(QMouseEvent *e) override {
        if (e->pos().y() > HDR_H) return;
        int x = e->pos().x();
        for (auto &c : cols) {
            if (x >= c.x && x < c.x + c.w) { set_sort(c.sc); break; }
        }
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        int W = width(), H = height();
        p.fillRect(rect(), C_BG2);

        /* header row */
        p.fillRect(0, 0, W, HDR_H, g_dark_mode ? QColor(30,37,46) : QColor(190,198,208));
        p.setFont(QFont("Monospace", 8, QFont::Bold));
        for (auto &c : cols) {
            bool active = (c.sc == sort_col) && (c.sc != SORT_CPU || sort_col == SORT_CPU);
            /* special case — column S is not sortable */
            bool sortable = (std::string(c.hdr) != "S");
            if (!sortable) { p.setPen(C_DIM); p.drawText(c.x, 15, c.hdr); continue; }
            p.setPen(active ? C_CPU : C_DIM);
            QString lbl = active ? (std::string("▼")+c.hdr).c_str() : c.hdr;
            p.drawText(c.x, 15, lbl);
        }

        /* process counter (right) */
        p.setFont(QFont("Monospace", 8));
        p.setPen(C_DIM);
        p.drawText(W-160, 15, QString("%1 %2 / %3")
            .arg(show_all?"All":"Top")
            .arg(display_count()).arg(procs.size()));

        p.setPen(C_BORDER);
        p.drawLine(0, HDR_H, W, HDR_H);

        /* rows */
        p.setFont(QFont("Monospace", 8));
        int y = HDR_H;
        int end_i = qMin(scroll_offset + visible_rows(), display_count());

        for (int i = scroll_offset; i < end_i && y < H-2; i++) {
            const auto &pr = procs[i];
            if (i%2==0) p.fillRect(0, y, W, ROW_H-1,
                g_dark_mode ? QColor(25,32,41) : QColor(200,206,214));

            QColor cpu_col = pr.cpu_pct>50?C_HIGH:pr.cpu_pct>20?C_MED:C_TEXT;
            QColor mem_col = pr.mem_pct>20?C_HIGH:pr.mem_pct>10?C_SWAP:C_TEXT;
            QColor ni_col  = pr.nice<0?C_HIGH:pr.nice>0?C_LOW:C_TEXT;
            QColor sc_col  = pr.state=="R"?C_LOW:pr.state=="S"?C_DIM:C_SWAP;

            int yt = y + 13;
            p.setPen(C_DIM);   p.drawText(cols[0].x, yt, QString::number(pr.pid));

            QString usr = QString::fromStdString(pr.user);
            if (usr.length()>8) usr=usr.left(7)+"…";
            p.setPen(C_TEXT);  p.drawText(cols[1].x, yt, usr);

            p.setPen(ni_col);
            p.drawText(cols[2].x, yt, QString("%1/%2").arg(pr.priority).arg(pr.nice));

            QString nm = QString::fromStdString(pr.name);
            if (nm.length()>16) nm=nm.left(15)+"…";
            p.setPen(C_TEXT);  p.drawText(cols[3].x, yt, nm);

            p.setPen(cpu_col); p.drawText(cols[4].x, yt, QString::number(pr.cpu_pct,'f',1));
            p.setPen(mem_col); p.drawText(cols[5].x, yt, QString::number(pr.mem_pct,'f',1));
            p.setPen(C_DIM);   p.drawText(cols[6].x, yt, fmt_kb(pr.virt_kb));
            p.setPen(C_DISK_R);p.drawText(cols[7].x, yt, fmt_io(pr.read_bytes));
            p.setPen(C_RAM);   p.drawText(cols[8].x, yt, fmt_io(pr.write_bytes));
            p.setPen(C_DIM);   p.drawText(cols[9].x, yt, QString::number(pr.fd_count));
            p.setPen(sc_col);  p.drawText(cols[10].x,yt, QString::fromStdString(pr.state));
            p.setPen(C_DIM);   p.drawText(cols[11].x,yt, fmt_start(pr.start_time_s));

            y += ROW_H;
        }

        /* scrollbar */
        int total = display_count();
        int vis   = visible_rows();
        if (total > vis) {
            int bh = H - HDR_H;
            int th = qMax(16, bh * vis / total);
            int ty = HDR_H + (bh-th) * scroll_offset / qMax(1, total-vis);
            p.fillRect(W-5, HDR_H, 4, bh,
                g_dark_mode ? QColor(30,37,46) : QColor(190,198,208));
            p.fillRect(W-5, ty, 4, th, C_DIM);
        }
    }
};

/* ══════════════════════════════════════════
   MAIN WINDOW
   ══════════════════════════════════════════ */


static void apply_theme(bool dark) {
    g_dark_mode = dark;
    if (dark) {
        C_BG     = {13,  17,  23};   C_BG2    = {22,  27,  34};
        C_BORDER = {48,  54,  61};   C_TEXT   = {201, 209, 217};
        C_DIM    = {110, 118, 129};
        C_CPU    = {56,  139, 253};  C_RAM    = {63,  185, 80};
        C_CACHE  = {88,  166, 255};  C_SWAP   = {255, 166, 0};
        C_DISK_R = {80,  200, 100};  C_DISK_W = {40,  170, 80};
        C_NET_RX = {138, 101, 255};  C_NET_TX = {240, 136, 62};
        C_HIGH   = {255, 80,  80};   C_MED    = {255, 200, 50};  C_LOW = {63, 185, 80};
    } else {
        /* Light theme — mirror of dark theme with inverted brightness */
        C_BG     = {210, 215, 222};  /* light gray background — not white */
        C_BG2    = {222, 227, 234};  /* cards slightly lighter */
        C_BORDER = {175, 183, 193};  /* borders — gray, visible on background */
        C_TEXT   = {28,  35,  44};   /* near-black — high readability */
        C_DIM    = {90,  100, 112};  /* gray dim — darker than background */
        /* Accent colors — same saturated tones as dark theme */
        C_CPU    = {25,  95,  200};  C_RAM    = {25,  135, 55};
        C_CACHE  = {35,  105, 190};  C_SWAP   = {185, 105, 0};
        C_DISK_R = {40,  160, 70};   C_DISK_W = {20,  130, 55};
        C_NET_RX = {105, 55,  185};  C_NET_TX = {185, 90,  15};
        C_HIGH   = {185, 35,  35};   C_MED    = {165, 125, 0};  C_LOW = {25, 135, 55};
    }
}

class QtTop : public QMainWindow {
    CpuWidget    *cpu_w;
    MemWidget    *mem_w;
    HwBarWidget  *hw_w;
    IoWidget     *io_w;
    ProcWidget   *proc_w;
    HwInfo        hw_info;
    QLabel     *header_lbl;
    QTimer     *timer;
    float       interval_s = 1.0f;
    /* sort managed by ProcWidget */
    bool        paused = false;

    // previous CPU stats for delta calculation
    std::vector<CpuStat> prev_cores;
    CpuStat prev_total{};

    DiskStat prev_disk{};
    NetStat  prev_net{};

    // load average history
    std::vector<float> cpu_avg_hist;

public:
    QtTop(QWidget *p=nullptr) : QMainWindow(p) {
        setWindowTitle("QttTop — Art2Dec SoftLab");
        resize(900, 720);

        // Dark palette
        QPalette pal;
        pal.setColor(QPalette::Window,     C_BG);
        pal.setColor(QPalette::WindowText, C_TEXT);
        pal.setColor(QPalette::Base,       C_BG2);
        pal.setColor(QPalette::Button,     C_BG2);
        pal.setColor(QPalette::ButtonText, C_TEXT);
        setPalette(pal);
        setStyleSheet("QMainWindow{background:#0d1117;}"
                      "QPushButton{background:#22272e;color:#cdd1d9;border:1px solid #30363d;"
                      "border-radius:4px;padding:3px 10px;}"
                      "QPushButton:hover{background:#2d333b;}"
                      "QPushButton:checked{background:#1f6feb;color:white;border-color:#1f6feb;}");

        QWidget *central = new QWidget;
        QVBoxLayout *vlay = new QVBoxLayout(central);
        vlay->setSpacing(4); vlay->setContentsMargins(6,6,6,6);

        // ── Header ──
        QHBoxLayout *hdr = new QHBoxLayout;
        header_lbl = new QLabel;
        header_lbl->setFont(QFont("Monospace", 9));
        header_lbl->setStyleSheet("color:#8b949e;");  /* updated on theme change */
        hdr->addWidget(header_lbl, 1);

        // Buttons
        auto mk_btn = [&](const QString &txt, bool checkable=false) {
            QPushButton *b = new QPushButton(txt);
            b->setCheckable(checkable);
            b->setFont(QFont("Monospace", 9));
            hdr->addWidget(b);
            return b;
        };
        QPushButton *btn_pause  = mk_btn("⏸ Pause", true);
        QPushButton *btn_1s     = mk_btn("1s", true);
        QPushButton *btn_2s     = mk_btn("2s", true);
        QPushButton *btn_sort_c = mk_btn("Sort CPU", true);
        QPushButton *btn_sort_m = mk_btn("Sort MEM", true);
        QPushButton *btn_all    = mk_btn("Top 15", true);
        QPushButton *btn_theme  = mk_btn("☀ Light", true);
        QPushButton *btn_about  = mk_btn("About");
        btn_1s->setChecked(true);
        btn_sort_c->setChecked(true);

        connect(btn_pause, &QPushButton::toggled, [&,btn_pause](bool on){
            paused = on;
            btn_pause->setText(on ? "▶ Resume" : "⏸ Pause");
        });
        connect(btn_1s, &QPushButton::clicked, [&,btn_1s,btn_2s](){
            interval_s=1.0f; timer->setInterval(1000);
            btn_1s->setChecked(true); btn_2s->setChecked(false);
        });
        connect(btn_2s, &QPushButton::clicked, [&,btn_1s,btn_2s](){
            interval_s=2.0f; timer->setInterval(2000);
            btn_2s->setChecked(true); btn_1s->setChecked(false);
        });
        connect(btn_sort_c, &QPushButton::clicked, [&,btn_sort_c,btn_sort_m](){
            btn_sort_c->setChecked(true); btn_sort_m->setChecked(false);
            proc_w->set_sort_cpu(true);
        });
        connect(btn_sort_m, &QPushButton::clicked, [&,btn_sort_c,btn_sort_m](){
            btn_sort_m->setChecked(true); btn_sort_c->setChecked(false);
            proc_w->set_sort_cpu(false);
        });
        connect(btn_all, &QPushButton::toggled, [&,btn_all](bool all){
            proc_w->toggle_all();
            btn_all->setText(all ? "All procs" : "Top 15");
        });
        connect(btn_theme, &QPushButton::toggled, [&,btn_theme](bool light){
            apply_theme(!light);
            btn_theme->setText(light ? "🌙 Dark" : "☀ Light");
            /* Update app palette */
            QPalette pal;
            pal.setColor(QPalette::Window,     C_BG);
            pal.setColor(QPalette::WindowText, C_TEXT);
            pal.setColor(QPalette::Base,       C_BG2);
            pal.setColor(QPalette::Button,     C_BG2);
            pal.setColor(QPalette::ButtonText, C_TEXT);
            qApp->setPalette(pal);
            QString btn_style = g_dark_mode
                ? "QMainWindow{background:#0d1117;}"
                  "QPushButton{background:#22272e;color:#cdd1d9;border:1px solid #30363d;"
                  "border-radius:4px;padding:3px 10px;}"
                  "QPushButton:hover{background:#2d333b;}"
                  "QPushButton:checked{background:#1f6feb;color:white;border-color:#1f6feb;}"
                : "QMainWindow{background:#f0f4f8;}"
                  "QPushButton{background:#ffffff;color:#1e2832;border:1px solid #b4bec8;"
                  "border-radius:4px;padding:3px 10px;}"
                  "QPushButton:hover{background:#e8f0f8;}"
                  "QPushButton:checked{background:#0064d2;color:white;border-color:#0064d2;}";
            setStyleSheet(btn_style);
            cpu_w->update(); mem_w->update(); io_w->update(); proc_w->update();
            header_lbl->setStyleSheet(g_dark_mode ? "color:#8b949e;" : "color:#607080;");
        });
        connect(btn_about, &QPushButton::clicked, [&](){
            QDialog *dlg = new QDialog(this);
            dlg->setWindowTitle("About QttTop");
            dlg->setFixedSize(360, 180);
            dlg->setStyleSheet(g_dark_mode
                ? "QDialog{background:#161b22;color:#cdd1d9;}"
                  "QLabel{color:#cdd1d9;} QPushButton{background:#22272e;color:#cdd1d9;"
                  "border:1px solid #30363d;border-radius:4px;padding:4px 20px;}"
                  "QPushButton:hover{background:#2d333b;}"
                : "QDialog{background:#c8cfd8;color:#1c232c;}"
                  "QLabel{color:#1c232c;} QPushButton{background:#b8c0ca;color:#1c232c;"
                  "border:1px solid #afafbf;border-radius:4px;padding:4px 20px;}"
                  "QPushButton:hover{background:#aab2bc;}");
            QVBoxLayout *vl = new QVBoxLayout(dlg);
            vl->setSpacing(10);
            vl->setContentsMargins(30,24,30,20);
            auto mk_lbl = [&](const QString &txt, int sz=11, bool bold=false){
                QLabel *l = new QLabel(txt);
                QFont f("Monospace", sz);
                f.setBold(bold);
                l->setFont(f);
                l->setAlignment(Qt::AlignCenter);
                return l;
            };
            vl->addWidget(mk_lbl("Art2Dec SoftLab,  2026", 11, true));
            vl->addWidget(mk_lbl("QttTop  —  Performance Monitoring Tool", 10));
            vl->addWidget(mk_lbl("Igor Lukyanov  |  MIT License", 9));
            vl->addSpacing(8);
            QPushButton *ok = new QPushButton("Close");
            ok->setFont(QFont("Monospace", 10));
            connect(ok, &QPushButton::clicked, dlg, &QDialog::accept);
            vl->addWidget(ok, 0, Qt::AlignCenter);
            dlg->exec();
        });

        vlay->addLayout(hdr);

        // ── Widgets ──
        hw_info = detect_hw();
        cpu_w  = new CpuWidget;
        mem_w  = new MemWidget;
        hw_w   = new HwBarWidget(hw_info);
        io_w   = new IoWidget;
        proc_w = new ProcWidget;

        vlay->addWidget(cpu_w,  3);
        vlay->addWidget(mem_w,  2);
        vlay->addWidget(hw_w,   0);
        vlay->addWidget(io_w,   2);
        vlay->addWidget(proc_w, 4);

        setCentralWidget(central);

        // Initialize previous values for delta
        prev_cores = read_cpu_stats();
        prev_total = read_cpu_total();
        prev_disk  = read_disk();
        prev_net   = read_net();

        timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, &QtTop::refresh);
        timer->start(1000);
    }

private slots:
    void refresh() {
        if (paused) return;

        // ── CPU ──
        auto cur_cores = read_cpu_stats();
        auto cur_total = read_cpu_total();

        std::vector<float> core_pcts;
        for (int i = 0; i < (int)qMin(prev_cores.size(), cur_cores.size()); i++) {
            long long dt = cur_cores[i].total() - prev_cores[i].total();
            long long db = cur_cores[i].busy()  - prev_cores[i].busy();
            float pct = dt > 0 ? (float)db / dt * 100.0f : 0;
            core_pcts.push_back(qBound(0.0f, pct, 100.0f));
        }
        long long dt = cur_total.total() - prev_total.total();
        long long db = cur_total.busy()  - prev_total.busy();
        float total_pct = dt > 0 ? (float)db / dt * 100.0f : 0;
        total_pct = qBound(0.0f, total_pct, 100.0f);
        prev_cores = cur_cores;
        prev_total = cur_total;
        cpu_w->update_data(core_pcts, total_pct);

        // ── Memory ──
        auto mem = read_meminfo();
        mem_w->update_data(mem);

        // ── Disk + Network ──
        auto disk = read_disk();
        auto net  = read_net();
        io_w->update_data(disk, net, interval_s);
        prev_disk = disk;
        prev_net  = net;

        // ── Processes ──
        auto procs = read_procs(mem.total / 1024, interval_s);
        proc_w->update_data(procs);

        /* GPU load */
        int gpu_pct = read_gpu_percent();
        hw_w->update_gpu(gpu_pct);

        // ── Header update ──
        // uptime
        std::ifstream uf("/proc/uptime");
        double uptime_s = 0; uf >> uptime_s;
        int up_d = (int)(uptime_s/86400);
        int up_h = (int)(uptime_s/3600) % 24;
        int up_m = (int)(uptime_s/60) % 60;

        // load average
        std::ifstream lf("/proc/loadavg");
        float la1,la5,la15; lf >> la1 >> la5 >> la15;

        // hostname
        char host[256]=""; gethostname(host, sizeof(host));

        QString hdr_txt = QString("  %1   up %2d %3h %4m   "
                                  "load: %5 %6 %7   "
                                  "%8")
            .arg(host)
            .arg(up_d).arg(up_h,2,10,QChar('0')).arg(up_m,2,10,QChar('0'))
            .arg(la1,0,'f',2).arg(la5,0,'f',2).arg(la15,0,'f',2)
            .arg(QDateTime::currentDateTime().toString("hh:mm:ss"));
        header_lbl->setText(hdr_txt);
    }
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setStyle("Fusion");
    QtTop w;
    w.show();
    return app.exec();
}
