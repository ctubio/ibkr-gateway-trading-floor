#pragma once

// ── WAV Player ─────────────────────────────────────────────────────────────────

struct SoundQueue {
    std::mutex mutex;
    std::atomic<bool> running{true};
    std::thread worker;
    std::queue<int> queue;
    std::condition_variable cv;

    SoundQueue() {
        worker = std::thread([this]() { run(); });
    }

    ~SoundQueue() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            running = false;
        }
        PlaySoundA(NULL, NULL, 0);
        cv.notify_all();
        if (worker.joinable()) {
            worker.join();
        }
    }

    void enqueue(int resourceId, bool addQueue) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (!addQueue && !queue.empty()) return;
            queue.push(resourceId);
        }
        cv.notify_one();
    }

private:
    void run() {
        std::unique_lock<std::mutex> lock(mutex);
        while (running) {
            cv.wait(lock, [this] { return !queue.empty() || !running; });
            if (!running && queue.empty())
                break;

            int resourceId = queue.front();
            queue.pop();
            lock.unlock();

            playSoundSync(resourceId);

            lock.lock();
        }
    }

    static void playSoundSync(int resourceId) {
        HRSRC hRes = FindResource(NULL, MAKEINTRESOURCE(resourceId), RT_RCDATA);
        if (!hRes) return;

        HGLOBAL hMem = LoadResource(NULL, hRes);
        if (!hMem) return;

        DWORD size = SizeofResource(NULL, hRes);
        void* pData = LockResource(hMem);
        if (!pData || size == 0) return;

        PlaySoundA(reinterpret_cast<LPCSTR>(pData), NULL, SND_MEMORY | SND_SYNC | SND_NODEFAULT);
    }
};

void PlaySound_Async(int resourceId, bool addQueue = true) {
    if (!playSounds) return;

    static SoundQueue soundQueue;
    soundQueue.enqueue(resourceId, addQueue);
}

// ── Shared TTS Engine ─────────────────────────────────────────────────────

class SharedTtsEngine {
    ISpVoice*  voice_        = nullptr;
    bool       ownsComInit_  = false;
    bool       comChecked_   = false;
    DWORD      ownerThread_  = 0;
    int        refCount_     = 0;
    std::mutex mutex_;

public:
    ~SharedTtsEngine() {
        if (voice_) {
            voice_->Speak(NULL, SVSFPurgeBeforeSpeak, NULL);
            voice_->Release();
            voice_ = nullptr;
        }
        if (ownsComInit_ && ownerThread_ == GetCurrentThreadId()) {
            CoUninitialize();
            ownsComInit_ = false;
        }
    }

    bool Acquire() {
        std::lock_guard<std::mutex> lk(mutex_);
        if (voice_) { ++refCount_; return true; }

        if (!comChecked_) {
            HRESULT comHr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
            if (FAILED(comHr) && comHr != RPC_E_CHANGED_MODE)
                return false;
            ownsComInit_ = SUCCEEDED(comHr);
            ownerThread_ = GetCurrentThreadId();
            comChecked_ = true;
        }
        HRESULT hr = CoCreateInstance(CLSID_SpVoice, NULL, CLSCTX_ALL, IID_ISpVoice, (void**)&voice_);
        if (FAILED(hr)) { voice_ = nullptr; return false; }

        TTS_ApplySavedVoice(voice_);
        refCount_ = 1;
        return true;
    }

    // Releases a reference. Once the last window still speaking releases
    // its reference, the engine stops any speech in progress and tears
    // itself down, so an idle app isn't holding a live SAPI engine.
    void Release() {
        std::lock_guard<std::mutex> lk(mutex_);
        if (!voice_ || refCount_ <= 0) return;
        if (--refCount_ > 0) return;
        voice_->Speak(NULL, SVSFPurgeBeforeSpeak, NULL);
        voice_->Release();
        voice_ = nullptr;
    }

    // Speaks `text` async, purging whatever the shared voice was doing
    // before (see class comment for the multi-window implication). No-op
    // if nobody currently holds a reference.
    void Speak(const std::string& text) {
        const std::wstring wideText = StringToWide(text);
        std::lock_guard<std::mutex> lk(mutex_);
        if (voice_) voice_->Speak(wideText.c_str(), SVSFlagsAsync | SVSFPurgeBeforeSpeak, NULL);
    }

    // Re-applies the (just-changed) saved voice token in place. No-op if
    // nobody currently holds a reference, the next Acquire() will pick up
    // the new token anyway via TTS_ApplySavedVoice.
    void ReapplySavedVoice() {
        std::lock_guard<std::mutex> lk(mutex_);
        if (voice_) TTS_ApplySavedVoice(voice_);
    }
};

SharedTtsEngine& SharedTts() {
    static SharedTtsEngine engine;
    return engine;
}