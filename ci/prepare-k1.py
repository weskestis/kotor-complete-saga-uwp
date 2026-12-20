# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare a pinned Boxedwine UWP checkout and audit the resulting MSIX."""
import argparse
from hashlib import sha256
from pathlib import Path
import shutil
import subprocess
import sys
from xml.etree import ElementTree as ET
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / "xbox" / "KotorSagaUWP"
SDK = "10.0.22621.0"
VERSION = "0.2.2.0"
NS = "http://schemas.microsoft.com/developer/msbuild/2003"
N = "{%s}" % NS
DLLS = ("SDL2.dll", "libgallium_wgl.dll", "libglapi.dll", "libuwp.dll",
        "opengl32.dll", "z-1.dll", "dxil.dll")
ET.register_namespace("", NS)


def require(value, problem):
    if not value:
        raise ValueError(problem)


def prepare(src, wine):
    if wine is not None:
        with ZipFile(wine) as z:
            require(z.testzip() is None, "Wine archive CRC failure")
            names = {Path(n).name.lower() for n in z.namelist()}
            require(not {"swkotor.exe", "dialog.tlk", "chitin.key", "mss32.dll",
                         "binkw32.dll", "campaign.k1s"} & names, "Unexpected game data")
    shutil.copytree(ROOT / "pc", src / "pc", dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
    subprocess.run([sys.executable, str(ROOT / "pc" / "integrate.py"), str(src)],
                   check=True, cwd=ROOT)
    base = src / "project" / "msvc" / "BoxedWine"
    app = base / "uwp"
    assets = sorted((PROJECT / "Assets").glob("*.png"))
    require(assets, "Missing logos")
    for png in assets:
        shutil.copyfile(png, app / "Assets" / png.name)
    # Keep the existing package identity and phone GUID for in-place upgrades.
    # SDL uses its non-XAML CoreWindow bootstrap. No shell pointer mode.
    manifest = (PROJECT / "Package.appxmanifest").read_text(encoding="utf-8-sig")
    manifest = manifest.replace('Version="0.1.6.1"', f'Version="{VERSION}"')
    manifest = manifest.replace('EntryPoint="KotorSaga.CP1D.PlatformProbe"', 'EntryPoint="uwp.App"')
    manifest = manifest.replace("KOTOR Saga CP1G", "KOTOR I")
    manifest = manifest.replace("Play the KOTOR I opening chapter with your PC data or explore imported rooms",
                                "Play KOTOR I with Classic or Remastered graphics")
    # The original host associated viewer files. The PC game uses LocalState.
    manifest = manifest[:manifest.index("<Extensions>")] + manifest[manifest.index("</Application>"):]
    manifest = manifest.replace('<uap:Capability Name="removableStorage" />',
                                '<Capability Name="codeGeneration" />')
    ET.fromstring(manifest)
    (app / "Package.appxmanifest").write_text(manifest, encoding="utf-8")
    shutil.copyfile(src / "license.txt", app / "Boxedwine-License.txt")
    if wine:
        shutil.copyfile(wine, app / "Wine.zip")

    # Use SDL's PCM device without the desktop-only WinMM MIDI extension.
    audio = src / "platform" / "sdl" / "knativeaudio.cpp"
    pcm = audio.read_text(encoding="utf-8-sig")
    branch = "#elif defined(BOXEDWINE_MSVC)"
    require(pcm.count(branch) == 1, "Unexpected Windows audio selection")
    audio.write_text(pcm.replace(branch, branch + " && !defined(BOXEDWINE_UWP)"),
                     encoding="utf-8")

    for name in ("BoxedWine", "libuwp", "uwp"):
        file = base / name / (name + ".vcxproj")
        project = ET.parse(file)
        root = project.getroot()
        for e in root.iter(N + "WindowsTargetPlatformVersion"):
            e.text = SDK
        for e in root.iter(N + "WholeProgramOptimization"):
            e.text = "false"
        for e in root.iter(N + "UseDotNetNativeToolchain"):
            e.text = "false"
        if name in ("BoxedWine","libuwp"):
            group = ET.SubElement(root,N + "ItemGroup")
            filename = "k1_dx11.cpp" if name == "BoxedWine" else "k1_progress.cpp"
            item = ET.SubElement(group,N+"ClCompile",Include=r"..\..\..\..\pc" + chr(92) + filename)
            ET.SubElement(item,N+"PrecompiledHeader").text = "NotUsing"
            ET.SubElement(item,N+"CompileAsWinRT").text = "false"
            ET.SubElement(item,N+"ExceptionHandling").text = "Sync"
        if name == "BoxedWine":
            for e in root.iter(N + "PreprocessorDefinitions"):
                if "BOXEDWINE_UWP" in (e.text or ""):
                    e.text = e.text.replace("BOXEDWINE_MIDI;", "")
            for group in root.iter(N + "ItemDefinitionGroup"):
                if "Release|x64" in group.get("Condition", ""):
                    cc = group.find(N + "ClCompile")
                    ET.SubElement(cc, N + "FunctionLevelLinking").text = "true"
        if name == "uwp":
            # Avoid installing the optional Visual Studio graphics designer and
            # remove the upstream temporary signing key and unused sample logos.
            for parent in list(root.iter()):
                for child in list(parent):
                    if child.tag in {N + "PackageCertificateKeyFile", N + "Image",
                                     N + "Content", N + "None"} or (
                            child.tag == N + "Import" and "VsGraphics" in child.get("Project", "")):
                        parent.remove(child)
            for e in root.iter(N + "AppxBundle"):
                e.text = "Never"
            for e in root.iter(N + "AdditionalDependencies"):
                if "BoxedWine.lib" in (e.text or ""):
                    # Resolve the UWP OpenGL import library before the desktop SDK.
                    e.text = (r"$(SolutionDir)deps\lib\opengl32.lib;$(SolutionDir)deps\lib\z.lib;"
                              r"$(SolutionDir)deps\lib\SDL2.lib;$(SolutionDir)x64\Release\libuwp\libuwp.lib;"
                              r"$(SolutionDir)x64\Release\BoxedWine.lib;gdi32.lib;ntdll.lib;onecore.lib;"
                              "WindowsApp.lib;d3d11.lib;d3d12.lib;dxgi.lib;dxguid.lib;%(AdditionalDependencies)")
            group = ET.SubElement(root, N + "ItemGroup")
            for png in assets:
                ET.SubElement(group, N + "Image", Include="Assets\\" + png.name)
            extra = ["pointer_arrow.png", "Boxedwine-License.txt"]
            if wine:
                extra.append("Wine.zip")
            for f in [*DLLS, *extra]:
                node = ET.SubElement(group, N + "Content", Include=f)
                ET.SubElement(node, N + "DeploymentContent").text = "true"
                ET.SubElement(node, N + "CopyToOutputDirectory").text = "PreserveNewest"
            shutil.copyfile(base / "deps" / "pointer_arrow.png", app / "pointer_arrow.png")
            for f in DLLS:
                if f not in ("libuwp.dll", "dxil.dll"):
                    shutil.copyfile(base / "deps" / "bin" / f, app / f)
        project.write(file, xml_declaration=True, encoding="utf-8")
    print("Prepared Xbox PC runtime for", VERSION)


def verify(package, wine):
    with ZipFile(package) as z:
        require(z.testzip() is None, "Invalid MSIX")
        manifest = ET.fromstring(z.read("AppxManifest.xml"))
        identity = manifest.find("{*}Identity").attrib
        require(identity["Version"] == VERSION and identity["ProcessorArchitecture"] == "x64" and
                identity["Publisher"] == "CN=KotorSagaDev" and
                identity["Name"] == "KotorSaga.CP1D.PlatformProbe", "Unexpected identity")
        files = {f.lower() for f in z.namelist()}
        exe = manifest.find(".//{*}Application").attrib["Executable"].lower()
        for f in (exe, *DLLS, "AppxSignature.p7x", "Boxedwine-License.txt"):
            require(f.lower() in files, f"Missing {f}")
        require({e.attrib["Name"] for e in manifest.findall(".//{*}Capabilities/*")} ==
                {"codeGeneration"}, "Unexpected capability")
        for f in files:
            if f == exe:
                continue
            require(Path(f).suffix not in {".exe", ".rim", ".mod", ".k1s", ".tlk", ".key",
                    ".erf", ".bif", ".tpc", ".pfx", ".mdl", ".mdx", ".bik"} and
                    Path(f).name not in {"mss32.dll", "binkw32.dll"}, f"Unexpected file {f}")
        require(b"d3d11.dll" in z.read(next(f for f in z.namelist() if f.lower()==exe)).lower() or
                any(b"d3d11.dll" in z.read(f).lower() for f in z.namelist() if f.lower()=="libuwp.dll"),
                "No Direct3D 11 linkage")
        if wine:
            require(sha256(z.read("Wine.zip")).digest() == sha256(wine.read_bytes()).digest(),
                    "Packaged Wine.zip mismatch")
        print("Verified runtime MSIX contents", identity, "Wine included", bool(wine),
              "SHA256", sha256(package.read_bytes()).hexdigest())


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("path", type=Path)
    p.add_argument("--wine", type=Path)
    p.add_argument("--verify", action="store_true")
    args = p.parse_args()
    (verify if args.verify else prepare)(args.path.resolve(), args.wine)
