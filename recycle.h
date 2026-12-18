#pragma once
#include "viewer.h"
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/implements.h>

// Veto a Shell fallback to permanent deletion, e.g. on an unsupported volume.
class RecycleGuard final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          IFileOperationProgressSink> {
  public:
    HRESULT result = E_ABORT;
    Path path;
    FileStamp expected{};
    STDMETHOD(PreDeleteItem)(DWORD flags, IShellItem *item) override {
        SFGAOF attributes{};
        constexpr SFGAOF mask = SFGAO_FILESYSTEM | SFGAO_FOLDER;
        if (!(flags & TSF_DELETE_RECYCLE_IF_POSSIBLE) || !item ||
            FAILED(item->GetAttributes(mask, &attributes)) || attributes != SFGAO_FILESYSTEM ||
            fileStamp(path) != expected)
            return E_ABORT;
        return S_OK;
    }
    STDMETHOD(PostDeleteItem)(DWORD, IShellItem *, HRESULT hr, IShellItem *) override {
        result = hr;
        return S_OK;
    }
    STDMETHOD(StartOperations)() override { return S_OK; }
    STDMETHOD(FinishOperations)(HRESULT) override { return S_OK; }
    STDMETHOD(PreRenameItem)(DWORD, IShellItem *, LPCWSTR) override { return S_OK; }
    STDMETHOD(PostRenameItem)(DWORD, IShellItem *, LPCWSTR, HRESULT, IShellItem *) override { return S_OK; }
    STDMETHOD(PreMoveItem)(DWORD, IShellItem *, IShellItem *, LPCWSTR) override { return S_OK; }
    STDMETHOD(PostMoveItem)(DWORD, IShellItem *, IShellItem *, LPCWSTR, HRESULT, IShellItem *) override {
        return S_OK;
    }
    STDMETHOD(PreCopyItem)(DWORD, IShellItem *, IShellItem *, LPCWSTR) override { return S_OK; }
    STDMETHOD(PostCopyItem)(DWORD, IShellItem *, IShellItem *, LPCWSTR, HRESULT, IShellItem *) override {
        return S_OK;
    }
    STDMETHOD(PreNewItem)(DWORD, IShellItem *, LPCWSTR) override { return S_OK; }
    STDMETHOD(PostNewItem)(DWORD, IShellItem *, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem *) override {
        return S_OK;
    }
    STDMETHOD(UpdateProgress)(UINT, UINT) override { return S_OK; }
    STDMETHOD(ResetTimer)() override { return S_OK; }
    STDMETHOD(PauseTimer)() override { return S_OK; }
    STDMETHOD(ResumeTimer)() override { return S_OK; }
};

inline bool recycleFile(HWND owner, const Path &path, const FileStamp &expected) {
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(path, ec)))
        return false;
    ComPtr<IShellItem> item;
    ComPtr<IFileOperation> operation;
    auto guard = Microsoft::WRL::Make<RecycleGuard>();
    if (!guard)
        return false;
    guard->path = path;
    guard->expected = expected;
    BOOL aborted = TRUE;
    return SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) &&
           SUCCEEDED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&operation))) &&
           SUCCEEDED(operation->SetOwnerWindow(owner)) &&
           SUCCEEDED(operation->SetOperationFlags(FOF_SILENT | FOF_NOCONFIRMATION | FOF_NOERRORUI |
                                                  FOFX_RECYCLEONDELETE | FOFX_EARLYFAILURE)) &&
           SUCCEEDED(operation->DeleteItem(item.Get(), guard.Get())) &&
           SUCCEEDED(operation->PerformOperations()) &&
           SUCCEEDED(operation->GetAnyOperationsAborted(&aborted)) && !aborted && SUCCEEDED(guard->result) &&
           !fs::exists(path, ec) && !ec;
}
