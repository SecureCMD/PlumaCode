// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/JumpList.h"

#include <QDir>
#include <QFileInfo>

#include <cstring>

#include <windows.h>
#include <objbase.h>
#include <objectarray.h>
#include <propsys.h>
#include <shobjidl.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace {

// PKEY_Title, written out: it would otherwise need propkey.h's GUIDs defined in one place.
const PROPERTYKEY kTitle = {{0xF29F85E0, 0x4FF9, 0x1068, {0xAB, 0x91, 0x08, 0x00, 0x2B, 0x27, 0xB3, 0xD9}}, 2};

const wchar_t* wide(const QString& text) {
    return reinterpret_cast<const wchar_t*>(text.utf16());
}

// A link that runs PlumaCode with `arguments`, shown as `title`.
ComPtr<IShellLinkW> link(const QString& exe, const QString& arguments, const QString& title, const QString& icon, int iconIndex) {
    ComPtr<IShellLinkW> shellLink;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shellLink)))) return nullptr;
    shellLink->SetPath(wide(exe));
    shellLink->SetArguments(wide(arguments));
    shellLink->SetIconLocation(wide(icon), iconIndex);
    shellLink->SetDescription(wide(title));
    ComPtr<IPropertyStore> properties;
    if (FAILED(shellLink.As(&properties))) return nullptr;
    // A PROPVARIANT holding the title (VT_LPWSTR), allocated as PropVariantClear() frees it.
    PROPVARIANT value;
    PropVariantInit(&value);
    const std::size_t bytes = (title.size() + 1) * sizeof(wchar_t);
    value.vt = VT_LPWSTR;
    value.pwszVal = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
    if (!value.pwszVal) return nullptr;
    memcpy(value.pwszVal, title.utf16(), bytes);
    const bool ok = SUCCEEDED(properties->SetValue(kTitle, value)) && SUCCEEDED(properties->Commit());
    PropVariantClear(&value);
    return ok ? shellLink : nullptr;
}

}  // namespace

namespace jumplist {

void update(const QStringList& folders, const QString& newWindow, const QString& category) {
    ComPtr<ICustomDestinationList> list;
    if (FAILED(CoCreateInstance(CLSID_DestinationList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&list)))) return;
    UINT maxSlots = 0;  // not "slots": a Qt keyword
    ComPtr<IObjectArray> removed;  // items the user took off the list: not added again
    if (FAILED(list->BeginList(&maxSlots, IID_PPV_ARGS(&removed)))) return;
    wchar_t path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    const QString exe = QString::fromWCharArray(path, int(length));

    QStringList removedArguments;
    UINT count = 0;
    if (removed && SUCCEEDED(removed->GetCount(&count))) {
        for (UINT i = 0; i < count; ++i) {
            ComPtr<IShellLinkW> item;
            wchar_t arguments[MAX_PATH * 2] = {};
            if (SUCCEEDED(removed->GetAt(i, IID_PPV_ARGS(&item))) && SUCCEEDED(item->GetArguments(arguments, MAX_PATH * 2)))
                removedArguments.append(QString::fromWCharArray(arguments));
        }
    }

    ComPtr<IObjectCollection> recent;
    if (SUCCEEDED(CoCreateInstance(CLSID_EnumerableObjectCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&recent)))) {
        UINT added = 0;
        for (const QString& folder : folders) {
            if (added >= maxSlots) break;
            const QString arguments = QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(folder));
            if (removedArguments.contains(arguments)) continue;
            const QString name = QFileInfo(folder).fileName().isEmpty() ? QDir::toNativeSeparators(folder) : QFileInfo(folder).fileName();
            // shell32.dll's icon 3: a closed folder.
            if (ComPtr<IShellLinkW> item = link(exe, arguments, name, QStringLiteral("shell32.dll"), 3)) {
                recent->AddObject(item.Get());
                ++added;
            }
        }
        ComPtr<IObjectArray> array;
        if (added > 0 && SUCCEEDED(recent.As(&array))) list->AppendCategory(wide(category), array.Get());
    }

    ComPtr<IObjectCollection> tasks;
    if (SUCCEEDED(CoCreateInstance(CLSID_EnumerableObjectCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&tasks)))) {
        if (ComPtr<IShellLinkW> item = link(exe, QStringLiteral("-n"), newWindow, exe, 0)) {
            tasks->AddObject(item.Get());
            ComPtr<IObjectArray> array;
            if (SUCCEEDED(tasks.As(&array))) list->AddUserTasks(array.Get());
        }
    }
    list->CommitList();
}

}  // namespace jumplist
