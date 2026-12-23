#pragma once
// 轻量 COM 智能指针，替代 ATL CComPtr（避免依赖 atlbase.h，MinGW/MSVC 通用）
template <class T>
class ComPtr {
public:
    ComPtr() : p_(nullptr) {}
    ComPtr(T* p) : p_(p) { if (p_) p_->AddRef(); }
    ComPtr(const ComPtr& o) : p_(o.p_) { if (p_) p_->AddRef(); }
    ~ComPtr() { if (p_) p_->Release(); }

    ComPtr& operator=(T* p) {
        if (p_ != p) { if (p_) p_->Release(); p_ = p; if (p_) p_->AddRef(); }
        return *this;
    }
    ComPtr& operator=(const ComPtr& o) {
        if (p_ != o.p_) { if (p_) p_->Release(); p_ = o.p_; if (p_) p_->AddRef(); }
        return *this;
    }

    T* operator->() const { return p_; }
    operator T*() const { return p_; }
    T** operator&() { return &p_; }
    T* get() const { return p_; }

    void Release() { if (p_) { p_->Release(); p_ = nullptr; } }
    bool operator!() const { return p_ == nullptr; }
    explicit operator bool() const { return p_ != nullptr; }

private:
    T* p_;
};

// 简化版 IID_PPV_ARGS（若 SDK 未定义）
#ifndef IID_PPV_ARGS
#define IID_PPV_ARGS(ppType) __uuidof(**(ppType)), reinterpret_cast<void**>(ppType)
#endif
