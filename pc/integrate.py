# SPDX-License-Identifier: GPL-2.0-or-later
"""Specialize the pinned Boxedwine host to the installed KOTOR I PC game."""
from pathlib import Path
import subprocess
import sys

def edit(path, old, new):
    s=path.read_text(encoding='utf-8')
    if s.count(old)!=1:
        raise ValueError(f"Unexpected upstream code in {path} near {old[:50]}")
    path.write_text(s.replace(old,new),encoding='utf-8')

def patch_camera(src):
    # The normal x64 translator uses the host FPU. Limit the pitch argument
    # before its push, using the existing synchronized CPU callback.
    asm=src/'source/emulation/cpu/x64/x64Asm.cpp'
    edit(asm, '#include "x64CPU.h"', '#include "x64CPU.h"\n#include "../../../../pc/k1_motion.hpp"')
    edit(asm, """    while (1) {
        this->op = this->fetch8();""", """    if (startOfOpIp==k1motion::pitchPush && cpu->isBig() &&
        !cpu->seg[CS].address && !cpu->seg[SS].address &&
        k1motion::pitchCall(*cpu->memory,startOfOpIp,currentOp->len)) {
        callFpuNoArg(k1motion::limitPitch<CPU>);
    }
    while (1) {
        this->op = this->fetch8();""")

def patch_dispatch(src):
    # Never place a reusable callback pointer into SDL's event queue. Killing
    # a guest thread wakes its Boxedwine wait even if that event is pending.
    sdl = src / 'platform/sdl'
    header = sdl / 'sdlcallback.h'
    h = header.read_text(encoding='utf-8')
    edit(header, h[h.index('class SdlCallback {'):h.index('U32 sdlDispatch(')], '''void k1RunUi(S32 id);
void k1StopUi();
bool k1UiClosing();

''')
    callback = sdl / 'sdlcallback.cpp'
    c = callback.read_text(encoding='utf-8')
    edit(callback, c[c.index('static SdlCallback* freeSdlCallbacks;'):c.rindex('#endif')], '''#include "../../pc/k1_dispatch.hpp"
static k1ui::Dispatch k1Queue;

void k1RunUi(S32 id) { k1Queue.run(id); }
void k1StopUi() { k1Queue.stop(); }
bool k1UiClosing() { return k1Queue.closing(); }

U32 sdlDispatch(std::function<U32()> p) {
    if (isMainthread()) return p();
    return k1Queue.send(std::move(p), [](S32 id) {
        SDL_Event e{};
        e.type = sdlCustomEvent;
        e.user.code = id;
        return sdlCustomEvent && sdlCustomEvent != (U32)-1 && SDL_PushEvent(&e) == 1;
    });
}

''')
    events = sdl / 'knativeinputSDL.cpp'
    c = events.read_text(encoding='utf-8')
    handler = '''            SdlCallback* callback = (SdlCallback*)e.user.data1;
            callback->result = (U32)callback->pfn();
            BOXEDWINE_CRITICAL_SECTION_WITH_CONDITION(callback->cond);
            BOXEDWINE_CONDITION_SIGNAL(callback->cond);'''
    if c.count(handler) != 3:
        raise ValueError('Expected all three SDL event consumers')
    events.write_text(c.replace(handler, '            k1RunUi(e.user.code);'), encoding='utf-8')
    # waitForEvent consumes a quit just like processEvents, but its caller
    # ignores its return value. Latch shutdown for the next loop check.
    edit(events, 'bool KNativeInputSDL::processEvents() {', '''bool KNativeInputSDL::processEvents() {
    if (k1UiClosing()) return false;''')
    edit(events, '''    if (e->type == SDL_QUIT) {
        KThread::setCurrentThread(nullptr);
        KProcessPtr p = KSystem::getProcess(10);
        if (p && !KSystem::shutingDown) {
            p->killAllThreads();
            KSystem::eraseProcess(p->id);
            return true;
        }
        return false;''', '''    if (e->type == SDL_QUIT || e->type == SDL_APP_TERMINATING) {
        // Release the senders before KSystem::destroy waits for worker exit.
        // Joining a worker here can deadlock on its pending UI callback.
        k1StopUi();
        return false;''')
    startup = src / 'source/sdl/startupArgs.cpp'
    edit(startup, '\tKSystem::destroy();', '''#ifdef BOXEDWINE_MULTI_THREADED
    extern void k1StopUi();
    k1StopUi();
#endif
    KSystem::destroy();''')


    # An invalid/unreadable Wine executable previously looked like a normal
    # game exit. Keep the cleanup path but surface the failure to k1Boot.
    edit(startup, '    x11_init();', '    x11_init();\n    bool k1Launched = false;')
    edit(startup, '            result = thread != nullptr;', '''            KThread::setCurrentThread(nullptr);
            result = thread != nullptr;
            k1Launched = result;
            if (!result) kwarn("KOTOR I: guest process could not be started");''')
    edit(startup, '    return true;\n}\n\nbool StartUpArgs::loadDefaultResource(',
                  '    return k1Launched;\n}\n\nbool StartUpArgs::loadDefaultResource(')
    main = src / 'source/sdl/main.cpp'
    edit(main, '        if (!startupArgs.apply()) {\n            return 1;',
               '        if (!startupArgs.apply()) {\n            KNativeSystem::cleanup();\n            return 1;')


def patch_workers(src):
    # KThread::cleanup removes the guest thread from its process BEFORE the
    # native worker releases code pages. Empty process lists alone cannot
    # authorize freeing the global decoder caches, page memory or X server.
    system = src / 'source/kernel/ksystem.cpp'
    edit(system, '#include "boxedwine.h"', '#include "boxedwine.h"\n#include <chrono>\n#include <thread>')
    edit(system, '''        if (!p) {
            break;
        }
        p->killAllThreads();''', '''        if (!p) {
#ifdef BOXEDWINE_BINARY_TRANSLATOR
            extern std::atomic<int> platformThreadCount;
            if (platformThreadCount.load() != 0) {
                // No locks held. A worker may also finish creating another
                // guest process, so recheck the process list on each pass.
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
#endif
            break;
        }
        p->killAllThreads();''')
    cpu = src / 'source/emulation/cpu/binaryTranslation/btCpu.cpp'
    edit(cpu, '''    platformThreadCount--;
    if (platformThreadCount == 0) {
        KSystem::shutingDown = true;
        KNativeSystem::postQuit();
    }''', '''    // Publish completion last. The main loop polls this counter every
    // 8 ms, so there is no need to access SDL after releasing the worker.
    process.reset();
    platformThreadCount--;''')
    # Publish the owned Windows handle and affinity before the worker enters
    # guest code. A suspended thread could be orphaned if ResumeThread failed.
    # startThread deletes the CPU object, so retain the handle before entering.
    win = src / 'platform/windows/platformThreads.cpp'
    edit(win, '#include <windows.h>', '#include <windows.h>\n#include <mutex>')
    edit(win, 'std::atomic<int> platformThreadCount = 0;', '''std::atomic<int> platformThreadCount = 0;
static std::mutex k1WorkerStartup;''')
    edit(win, '''    if (!pHandler) {
        pHandler = AddVectoredExceptionHandler(1,seh_filter);
    }
    cpu->startThread();''', '''    HANDLE handle;
    {
        std::lock_guard<std::mutex> guard(k1WorkerStartup);
        if (!pHandler) pHandler = AddVectoredExceptionHandler(1, seh_filter);
        handle = reinterpret_cast<HANDLE>(cpu->nativeHandle);
    }
    cpu->startThread();
    CloseHandle(handle);''')
    edit(win, '''    platformThreadCount++;
    BtCPU* cpu = (BtCPU*)thread->cpu;
    cpu->nativeHandle = (U64)CreateThread(nullptr, 0, platformThreadProc, thread, CREATE_SUSPENDED, nullptr);
    if (!cpu->nativeHandle) {''', '''    std::unique_lock<std::mutex> guard(k1WorkerStartup);
    platformThreadCount++;
    BtCPU* cpu = (BtCPU*)thread->cpu;
    cpu->nativeHandle = (U64)CreateThread(nullptr, 0, platformThreadProc, thread, 0, nullptr);
    if (!cpu->nativeHandle) {
        platformThreadCount--;
        guard.unlock();''')
    edit(win, 'Platform::setCpuAffinityForThread(KThread::currentThread(),',
              'Platform::setCpuAffinityForThread(thread,')
    edit(win, '    ResumeThread((HANDLE)cpu->nativeHandle);', '')

    # A failed ELF inspection/load leaves a registered but unscheduled thread.
    # It has no host worker to receive termination or signal its removal.
    process = src / 'source/kernel/kprocess.cpp'
    inspect = '    FsOpenNode* openNode=ElfLoader::inspectNode(currentDirectory, node, loader, interpreter, interpreterArgs);'
    edit(process, inspect + '''
    if (!openNode) {
        return nullptr;''', inspect + '''
    if (!openNode) {
        this->deleteThread(thread);
        KThread::setCurrentThread(nullptr);
        return nullptr;''')
    edit(process, '''        scheduleThread(thread);
    } else {
        if (openNode) {
            openNode->close();
            delete openNode;
        }
    }
    return thread;''', '''        scheduleThread(thread);
    } else {
        openNode->close();
        delete openNode;
        this->deleteThread(thread);
        KThread::setCurrentThread(nullptr);
        return nullptr;
    }
    return thread;''')


def patch_audio(src):
    audio = src / 'platform/sdl/kdspaudio.cpp'
    c = audio.read_text(encoding='utf-8')
    # Preserve the pinned guest AFMT mappings and the driver's capacity API.
    mapping = c[c.index('\tU32 getSdlFormat('):c.index('\tSDL_AudioSpec want')]
    tail = c[c.index('#define DSP_BUFFER_SIZE'):]
    if 'SDL_BuildAudioCVT(' not in tail or 'void KDspAudio::shutdown()' not in tail:
        raise ValueError('Unexpected SDL PCM backend')
    edit(audio, tail, '''#include "../../pc/k1_audio.hpp"

class KDspAudioSdl : public KDspAudio {
    k1audio::Output output;
''' + mapping + '''
public:
    void openAudio(U32 format, U32 freq, U32 channels) override {
        output.open(static_cast<SDL_AudioFormat>(getSdlFormat(format)), freq, channels,
                    KSystem::soundEnabled, KSystem::getMilliesSinceStart());
    }
    bool isOpen() override { return output.isOpen(); }
    void closeAudio() override { output.close(); }
    U32 writeAudio(U8* data, U32 len) override {
        return output.write(data, len, KSystem::getMilliesSinceStart());
    }
    U32 getFragmentSize() override { return 4096; }
    U32 getBufferSize() override { return 0; }
    U32 getBufferCapacity() override { return 32768; }
};

std::shared_ptr<KDspAudio> KDspAudio::createDspAudio() {
    return std::make_shared<KDspAudioSdl>();
}

void KDspAudio::shutdown() {
    k1audio::Output::shutdown();
}
''')
    # A rate change needs the same reopen as format/channel changes.
    dsp = src / 'source/kernel/devs/devdsp.cpp'
    edit(dsp, 'this->freq = memory->readd(IOCTL_ARG1);', '''{
            const U32 rate = memory->readd(IOCTL_ARG1);
            if (rate && rate != this->freq) {
                this->audio->closeAudio();
                this->freq = rate;
            }
        }''')


def install(src):
    base=src/'project/msvc/BoxedWine'
    lib=base/'libuwp/libuwp.cpp'
    with lib.open('a',encoding='utf-8') as f:
        f.write(r"""
LIBAPI bool k1Locations(char* data, char* app, unsigned capacity) {
    try {
        auto local=winrt::to_string(winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path());
        auto installed=winrt::to_string(winrt::Windows::ApplicationModel::Package::Current().InstalledLocation().Path());
        if(local.empty() || installed.empty() || local.size()>=capacity || installed.size()>=capacity)return false;
        return !strcpy_s(data,capacity,local.c_str()) && !strcpy_s(app,capacity,installed.c_str());
    } catch(...) {return false;}
}
""")
    proj=base/'BoxedWine/BoxedWine.vcxproj'
    anchor=r'<ClCompile Include="..\..\..\..\platform\sdl\knativesystem.cpp" />'
    edit(proj,anchor,anchor+'\n    '+r'<ClCompile Include="..\..\..\..\pc\boot.cpp" />')
    sdl=src/'platform/sdl/knativesystem.cpp'
    edit(sdl,'int main(int argc, char** argv) {',"""
extern "C" __declspec(dllimport) bool k1Locations(char*,char*,unsigned);
int k1Boot();
int main(int argc, char** argv) {""")
    edit(sdl,'return boxedmain(argc, (const char**)argv);','return k1Boot();')
    before=sdl.read_text(encoding='utf-8')
    a=before.index('BString KNativeSystem::getLocalDirectory() {')
    b=before.index('bool KNativeSystem::clipboardHasText()',a)
    edit(sdl,before[a:b],r"""BString KNativeSystem::getLocalDirectory() {
    char state[1024]{},installed[1024]{};
    if(!k1Locations(state,installed,1024))return BString::empty;
    return BString::copy(state)+"\\";
}

""")
    main=src/'source/sdl/main.cpp'
    s=main.read_text()
    a=s.index('#ifdef BOXEDWINE_MSVC',s.index('int boxedmain('))
    b=s.index('#ifdef _DEBUG',a)
    edit(main,s[a:b],'')
    # i386 libGL starts with ENDBR32 in compiler-generated frame_dummy.
    # The legacy i586 CPU model executes the 0F 1E /r hint as a NOP, just
    # like 0F 1F /r. Consume the ModR/M byte in both operand-size tables.
    decoder=src/'source/emulation/cpu/decoder.cpp'
    for first in ('nullptr','&seePrefetch'):
        row=first+', nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &decodeHintNop,'
        edit(decoder,row,row.replace('nullptr, &decodeHintNop,','&decodeHintNop, &decodeHintNop,'))
    # Specialize the existing local movement timestep threshold at decode
    # time. Keep the original executable and all guest data untouched.
    data=src/'source/emulation/cpu/x64/x64Data.cpp'
    edit(data, '#include "x64Data.h"', '#include "x64Data.h"\n#include "../../../../pc/k1_motion.hpp"')
    edit(data, """    result |= ((U32)this->fetch16()) << 16;
    return result;""", """    result |= ((U32)this->fetch16()) << 16;
    if ((this->startOfOpIp == k1motion::compare || this->startOfOpIp == k1motion::assign) &&
        this->cpu->isBig() && !this->cpu->seg[CS].address) {
        return k1motion::operand(*this->cpu->memory, this->startOfOpIp, this->ip, result);
    }
    return result;""")
    patch_camera(src)
    patch_audio(src)
    for tool in ('corewindow.py','controls.py','vertex.py','multitex.py','saves.py','uwpgl.py','ownership.py'):
        subprocess.run([sys.executable,str(Path(__file__).with_name(tool)),str(src)],check=True)

    patch_dispatch(src)
    patch_workers(src)

if __name__=='__main__':
    install(Path(sys.argv[1]).resolve())
