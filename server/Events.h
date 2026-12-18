// Events.h — SSE 事件的發佈／訂閱中心（執行緒安全；只放在 server/，可以使用 STL）
//
// 每個 /api/events 連線是一個 Subscriber，各有自己的佇列。publish() 把事件放進「每一個」訂閱者的佇列並喚醒它；
// 連線那一端的執行緒用 wait() 取事件（逾時就送心跳）。連線關閉時一定要 unsubscribe()，否則佇列會一直長大，
// 所以佇列有上限（超過就丟掉最舊的），避免慢的客戶端拖垮記憶體。

#ifndef SERVER_EVENTS_H
#define SERVER_EVENTS_H

#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class EventHub {
public:
    struct Subscriber {
        std::mutex mutex;
        std::condition_variable wake;
        std::deque<std::string> queue;
        bool closed = false;
    };

    // 新增一個訂閱者
    std::shared_ptr<Subscriber> subscribe() {
        std::shared_ptr<Subscriber> sub = std::make_shared<Subscriber>();
        std::lock_guard<std::mutex> lock(mutex_);
        subscribers_.push_back(sub);
        return sub;
    }

    // 移除訂閱者（連線關閉時呼叫；重複呼叫無害）
    void unsubscribe(const std::shared_ptr<Subscriber>& sub) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (size_t i = 0; i < subscribers_.size(); i++) {
                if (subscribers_[i] == sub) {
                    subscribers_.erase(subscribers_.begin() + static_cast<long>(i));
                    break;
                }
            }
        }
        std::lock_guard<std::mutex> lock(sub->mutex);
        sub->closed = true;
        sub->wake.notify_all();
    }

    // 廣播一則事件（json 是一行合法 JSON）
    void publish(const std::string& json) {
        std::vector<std::shared_ptr<Subscriber> > copy;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            copy = subscribers_;
        }
        for (size_t i = 0; i < copy.size(); i++) {
            std::lock_guard<std::mutex> lock(copy[i]->mutex);
            if (copy[i]->queue.size() >= kMaxQueue) {
                copy[i]->queue.pop_front();
            }
            copy[i]->queue.push_back(json);
            copy[i]->wake.notify_one();
        }
    }

    // 等待下一則事件最多 timeoutMs 毫秒。有事件回傳 true 並放進 out；逾時或連線已關閉回傳 false（closed 另外告知）
    static bool wait(Subscriber& sub, int timeoutMs, std::string& out, bool& closed) {
        std::unique_lock<std::mutex> lock(sub.mutex);
        sub.wake.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                          [&sub] { return !sub.queue.empty() || sub.closed; });
        closed = sub.closed;
        if (!sub.queue.empty()) {
            out = sub.queue.front();
            sub.queue.pop_front();
            return true;
        }
        return false;
    }

    // 目前的連線數
    int count() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return static_cast<int>(subscribers_.size());
    }

    // 關閉全部連線（伺服器結束時）
    void closeAll() {
        std::vector<std::shared_ptr<Subscriber> > copy;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            copy = subscribers_;
        }
        for (size_t i = 0; i < copy.size(); i++) {
            std::lock_guard<std::mutex> lock(copy[i]->mutex);
            copy[i]->closed = true;
            copy[i]->wake.notify_all();
        }
    }

private:
    static const size_t kMaxQueue = 1000;
    mutable std::mutex mutex_;
    std::vector<std::shared_ptr<Subscriber> > subscribers_;
};

#endif  // SERVER_EVENTS_H
