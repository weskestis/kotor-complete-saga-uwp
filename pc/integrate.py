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
    edit(startup, '            result = thread != nullptr;', '''            result = thread != nullptr;
            k1Launched = result;
            if (!result) kwarn("KOTOR I: guest process could not be started");''')
    edit(startup, '    return true;\n}\n\nbool StartUpArgs::loadDefaultResource(',
                  '    return k1Launched;\n}\n\nbool StartUpArgs::loadDefaultResource(')
    main = src / 'source/sdl/main.cpp'
    edit(main, '        if (!startupArgs.apply()) {\n            return 1;',
               '        if (!startupArgs.apply()) {\n            KNativeSystem::cleanup();\n            return 1;')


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
    patch_audio(src)
    for tool in ('corewindow.py','controls.py','vertex.py','multitex.py','saves.py','uwpgl.py'):
        subprocess.run([sys.executable,str(Path(__file__).with_name(tool)),str(src)],check=True)

    patch_dispatch(src)

if __name__=='__main__':
    install(Path(sys.argv[1]).resolve())
