# SPDX-License-Identifier: MIT
# Copyright (c) 2026 SECURE CODE METADYNAMICS SL
#
# Checks that PlumaCode.app (-DAPP=...) carries the Finder extension as Finder needs it: an
# extension of the Finder Sync point, signed, sandboxed, and covered by the app's signature.

set(appex "${APP}/Contents/PlugIns/PlumaCodeFinder.appex")
if(NOT EXISTS "${appex}/Contents/MacOS/PlumaCodeFinder")
    message(FATAL_ERROR "No Finder extension in ${APP}")
endif()
execute_process(COMMAND plutil -extract NSExtension.NSExtensionPointIdentifier raw "${appex}/Contents/Info.plist"
                OUTPUT_VARIABLE point OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE failed)
if(failed OR NOT point STREQUAL "com.apple.FinderSync")
    message(FATAL_ERROR "The extension is not a Finder Sync extension: '${point}'")
endif()
execute_process(COMMAND codesign -d --entitlements - --xml "${appex}"
                OUTPUT_VARIABLE entitlements ERROR_QUIET RESULT_VARIABLE failed)
if(failed OR NOT entitlements MATCHES "com.apple.security.app-sandbox</key><true/>")
    message(FATAL_ERROR "The extension is not signed with the App Sandbox: ${entitlements}")
endif()
execute_process(COMMAND codesign --verify --deep --strict "${APP}" RESULT_VARIABLE failed ERROR_VARIABLE why)
if(failed)
    message(FATAL_ERROR "The app's signature does not verify: ${why}")
endif()
message(STATUS "Finder extension OK")
