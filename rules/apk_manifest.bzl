"""The AndroidManifest.xml of a `c_apk` (rules/apk.bzl), from its declaration.

Everything that reaches the XML is a fixed text of this file, a number, or a string that `c_apk` (rules/c.bzl) has checked against a closed
set of characters, none of which can close an attribute or add an element. There is no way to hand over manifest XML.
Fixed here: minSdk 28, targetSdk 35 (plan P320, section 5), one NativeActivity, `extractNativeLibs="false"` (the 16 KB aligned, stored
object is mapped from the APK), and `hasCode` "true" exactly when there are `java_classes`.
"""

_PERMISSIONS = {"INTERNET": "android.permission.INTERNET", "RECEIVE_BOOT_COMPLETED": "android.permission.RECEIVE_BOOT_COMPLETED"}
_RECEIVER_PERMISSIONS = {"BIND_DEVICE_ADMIN": "android.permission.BIND_DEVICE_ADMIN"}
_ACTIONS = {"BOOT_COMPLETED": "android.intent.action.BOOT_COMPLETED", "DEVICE_ADMIN_ENABLED": "android.app.action.DEVICE_ADMIN_ENABLED"}
_CATEGORIES = {"DEFAULT": "android.intent.category.DEFAULT", "HOME": "android.intent.category.HOME"}

def _bool(value):
    return "true" if value else "false"

def _receiver(receiver):
    lines = [
        "    <receiver",
        '        android:name="{}"'.format(receiver["name"]),
    ]
    if receiver["permission"]:
        lines.append('        android:permission="{}"'.format(_RECEIVER_PERMISSIONS[receiver["permission"]]))
    lines.append('        android:exported="{}">'.format(_bool(receiver["exported"])))
    for name, resource in receiver["meta_data"].items():
        lines.append('      <meta-data android:name="{}" android:resource="@xml/{}" />'.format(name, resource))
    if receiver["actions"]:
        lines.append("      <intent-filter>")
        lines += ['        <action android:name="{}" />'.format(_ACTIONS[a]) for a in receiver["actions"]]
        lines.append("      </intent-filter>")
    lines.append("    </receiver>")
    return lines

def _activity(a, lib_name):
    lines = [
        "    <activity",
        '        android:name="android.app.NativeActivity"',
        '        android:exported="true"',
    ]
    for value, attribute in [(a.launch_mode, "launchMode"), (a.lock_task_mode, "lockTaskMode"), (a.soft_input_mode, "windowSoftInputMode")]:
        if value:
            lines.append('        android:{}="{}"'.format(attribute, value))
    if a.exclude_from_recents:
        lines.append('        android:excludeFromRecents="true"')
    lines += [
        '        android:screenOrientation="{}"'.format(a.orientation),
        '        android:configChanges="orientation|keyboardHidden|screenSize">',
        '      <meta-data android:name="android.app.lib_name" android:value="{}" />'.format(lib_name),
        "      <intent-filter>",
        '        <action android:name="android.intent.action.MAIN" />',
        '        <category android:name="android.intent.category.LAUNCHER" />',
    ]
    lines += ['        <category android:name="{}" />'.format(_CATEGORIES[c]) for c in a.categories]
    return lines + ["      </intent-filter>", "    </activity>"]

def apk_manifest(a, lib_name: str) -> str:
    """The text of the manifest for the attributes `a` of an `apk` whose NativeActivity loads `lib<lib_name>.so`."""
    lines = [
        '<?xml version="1.0" encoding="utf-8"?>',
        '<manifest xmlns:android="http://schemas.android.com/apk/res/android"',
        '    package="{}"'.format(a.package),
        '    android:versionCode="{}"'.format(a.version_code),
        '    android:versionName="{}">'.format(a.version_name),
        '  <uses-sdk android:minSdkVersion="28" android:targetSdkVersion="35" />',
    ]
    lines += ['  <uses-permission android:name="{}" />'.format(_PERMISSIONS[p]) for p in a.permissions]
    lines.append("  <application")
    if a.application_class:
        lines.append('      android:name="{}"'.format(a.application_class))
    lines += [
        '      android:label="{}"'.format(a.label),
        '      android:hasCode="{}"'.format(_bool(a.java_classes)),
        '      android:extractNativeLibs="false"',
        '      android:allowBackup="false">',
    ]
    lines += _activity(a, lib_name)
    for receiver in a.receivers:
        lines += _receiver(receiver)
    return "\n".join(lines + ["  </application>", "</manifest>", ""])
