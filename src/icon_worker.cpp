#include "icon_worker.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <utility>

namespace {

enum class TaskType { Icon, EnumFolder };

struct Task {
    TaskType type = TaskType::Icon;
    HWND notify = nullptr;
    std::wstring folder;
    std::wstring parsing;
    int px = 0;
    bool thumb = false;
};

constexpr int kWorkerCount = 3;
constexpr size_t kMaxPrefetchIcons = 48;

std::mutex g_mu;
std::condition_variable g_cv;
std::deque<Task> g_high;  // visible items requested by Show()
std::deque<Task> g_low;   // hover prefetch
std::unordered_set<std::wstring> g_inflight;

std::wstring MakeKey(const std::wstring& parsing, int px, bool thumb) {
    std::wstring k = parsing;
    k += L'|';
    k += std::to_wstring(px);
    k += thumb ? L't' : L'i';
    return k;
}

void PostIconResult(HWND notify, HICON h, const std::wstring& parsing, int px, bool thumb) {
    IconResult* res = new IconResult{parsing, px, thumb, h};
    if (!PostMessageW(notify, WM_APP_ICON_READY, 0, (LPARAM)res)) {
        if (h) DestroyIcon(h);
        delete res;
    }
}

void WorkerMain() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        Task t;
        {
            std::unique_lock<std::mutex> lk(g_mu);
            g_cv.wait(lk, [] { return !g_high.empty() || !g_low.empty(); });
            if (!g_high.empty()) {
                t = std::move(g_high.front());
                g_high.pop_front();
            } else {
                t = std::move(g_low.front());
                g_low.pop_front();
            }
        }

        if (t.type == TaskType::Icon) {
            HICON h = GetShellItemImage(t.parsing, t.px, /*iconOnly=*/!t.thumb);
            std::wstring key = MakeKey(t.parsing, t.px, t.thumb);
            {
                std::lock_guard<std::mutex> lk(g_mu);
                g_inflight.erase(key);
            }
            PostIconResult(t.notify, h, t.parsing, t.px, t.thumb);
        } else {
            std::vector<DeskItem> items;
            EnumerateDeskItems(t.folder, items, nullptr);

            // Queue plain icons (low priority) for the first items.
            {
                std::lock_guard<std::mutex> lk(g_mu);
                size_t n = items.size() < kMaxPrefetchIcons ? items.size() : kMaxPrefetchIcons;
                for (size_t i = 0; i < n; ++i) {
                    const std::wstring& p = items[i].parsing;
                    if (!g_inflight.insert(MakeKey(p, t.px, false)).second) continue;
                    Task ic;
                    ic.type = TaskType::Icon;
                    ic.notify = t.notify;
                    ic.parsing = p;
                    ic.px = t.px;
                    ic.thumb = false;
                    g_low.push_back(std::move(ic));
                }
            }
            g_cv.notify_all();

            FolderEnumResult* res = new FolderEnumResult{t.folder, std::move(items)};
            if (!PostMessageW(t.notify, WM_APP_FOLDER_ENUM, 0, (LPARAM)res)) delete res;
        }
    }
}

}  // namespace

void StartIconWorkers() {
    for (int i = 0; i < kWorkerCount; ++i) {
        std::thread(WorkerMain).detach();
    }
}

void EnqueueIconRequest(HWND notifyHwnd, std::wstring parsing, int px, bool thumb) {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_inflight.insert(MakeKey(parsing, px, thumb)).second) return;
        Task t;
        t.type = TaskType::Icon;
        t.notify = notifyHwnd;
        t.parsing = std::move(parsing);
        t.px = px;
        t.thumb = thumb;
        g_high.push_back(std::move(t));
    }
    g_cv.notify_one();
}

void EnqueueFolderPrefetch(HWND notifyHwnd, std::wstring folder, int px) {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        Task t;
        t.type = TaskType::EnumFolder;
        t.notify = notifyHwnd;
        t.folder = std::move(folder);
        t.px = px;
        g_low.push_back(std::move(t));
    }
    g_cv.notify_one();
}
