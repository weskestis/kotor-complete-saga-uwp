"""Check the packed application and its one x64 framework. Trust is checked by the installer."""
from pathlib import Path
from base64 import b64encode
import hashlib
import struct
import sys
import xml.etree.ElementTree as ET
from zipfile import ZipFile

NS = "{http://schemas.microsoft.com/appx/manifest/foundation/windows10}"


def require(ok, message):
    if not ok:
        raise ValueError(message)


def pe64_appcontainer(exe):
    require(exe[:2] == b"MZ", "Missing DOS header")
    p, = struct.unpack_from("<I", exe, 0x3C)
    require(exe[p:p+4] == b"PE\0\0", "Missing PE header")
    machine, = struct.unpack_from("<H", exe, p + 4)
    magic, = struct.unpack_from("<H", exe, p + 24)
    subsystem, flags = struct.unpack_from("<HH", exe, p + 24 + 68)
    require((machine, magic) == (0x8664, 0x20B), "Expected a native x64 PE32+ image")
    require(subsystem == 2 and flags & 0x1000, "Expected Windows GUI AppContainer")


def block_map(package):
    ns = "{http://schemas.microsoft.com/appx/2010/blockmap}"
    root = ET.fromstring(package.read("AppxBlockMap.xml"))
    require(root.get("HashMethod") == "http://www.w3.org/2001/04/xmlenc#sha256",
            "Unexpected block map digest")
    require(len(set(package.namelist())) == len(package.namelist()), "Duplicate package member")
    mapped = set()
    for item in root.findall(ns + "File"):
        name = item.attrib["Name"].replace("\\", "/")
        require(name not in mapped, "Duplicate file in block map")
        mapped.add(name)
        data = package.read(name)
        require(len(data) == int(item.attrib["Size"]), "File length mismatch for " + name)
        expected = [b.attrib["Hash"] for b in item.findall(ns + "Block")]
        actual = [b64encode(hashlib.sha256(data[i:i+65536]).digest()).decode("ascii")
                  for i in range(0, len(data), 65536)]
        require(actual == expected, "Block integrity failed for " + name)
    extra = {"[Content_Types].xml", "AppxMetadata/CodeIntegrity.cat",
             "AppxSignature.p7x", "AppxBlockMap.xml"}
    require(set(package.namelist()) - mapped <= extra and "AppxManifest.xml" in mapped,
            "Incomplete block map")


def check(app_path, dep_path, cer_path):
    source = ET.parse(Path(__file__).with_name("Package.appxmanifest"))
    expected = source.find(NS + "Identity").attrib
    with ZipFile(app_path) as app, ZipFile(dep_path) as dep:
        for package in (app, dep):
            require(package.testzip() is None, "Payload CRC failed")
            block_map(package)
        xml = app.read("AppxManifest.xml")
        root = ET.fromstring(xml)
        identity = root.find(NS + "Identity")
        for key, value in {**expected, "ProcessorArchitecture": "x64"}.items():
            require(identity.get(key) == value, "Unexpected package " + key)
        require(root.find(f"{NS}Dependencies/{NS}TargetDeviceFamily").get("Name") in
                ("Windows.Universal", "Windows.Xbox"), "Desktop package")
        applications = root.findall(f"{NS}Applications/{NS}Application")
        require(len(applications) == 1 and applications[0].get("Executable") == "K1NativeLab.exe",
                "Wrong entry executable")
        manifest = ET.tostring(root, encoding="unicode").lower()
        for flag in ("fulltrust", "mediumil", "windows.desktop", "boxedwine"):
            require(flag not in manifest, "Forbidden manifest setting " + flag)
        shaders = {f"Room{stage}{suffix}.cso" for stage in ("Mesh", "Light")
                   for suffix in ("VS", "PS")}
        for shader in shaders:
            require(app.read(shader).startswith(b"DXBC"), "Invalid shader " + shader)
        for entry in app.namelist():
            name = entry.lower()
            if entry in shaders or name in ("k1nativelab.exe", "assets/notice-reconstruction.txt", "assets/notice-media.txt", "assets/ffmpeg-lgpl.txt"):
                continue
            require(name.endswith((".xml", ".pri", ".png", ".cat", ".winmd", ".p7x")),
                    "Unexpected package payload " + name)
        pe64_appcontainer(app.read("K1NativeLab.exe"))
        # Check signer identity in the serialized PKCS#7, without trusting a
        # throwaway development root on the CI host or user's PC.
        signature = app.read("AppxSignature.p7x")
        cert = Path(cer_path).read_bytes()
        require(signature.startswith(b"PKCX") and cert and cert in signature,
                "Missing signature or public certificate mismatch")
        package_deps = root.findall(f"{NS}Dependencies/{NS}PackageDependency")
        dep_id = ET.fromstring(dep.read("AppxManifest.xml")).find(NS + "Identity")
        require(len(package_deps) == 1 and dep_id.get("Name") == "Microsoft.VCLibs.140.00"
                and dep_id.get("ProcessorArchitecture") == "x64", "Expected only x64 UWP VCLibs")
        for key in ("Name", "Publisher"):
            require(package_deps[0].get(key) == dep_id.get(key), "Dependency mismatch for " + key)
        actual = tuple(map(int, dep_id.get("Version").split(".")))
        minimum = tuple(map(int, package_deps[0].get("MinVersion").split(".")))
        require(actual >= minimum, "Framework is older than the package requires")
        print("Checked x64 AppContainer, manifest, package payload, signer identity and x64 VCLibs.")
        for path in (app_path, dep_path, cer_path):
            print(hashlib.sha256(Path(path).read_bytes()).hexdigest(), Path(path).name)


if __name__ == "__main__":
    check(*sys.argv[1:])
