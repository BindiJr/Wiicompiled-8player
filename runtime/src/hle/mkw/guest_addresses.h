#pragma once

// Named guest addresses (docs/8-player/40-backlog.md Q5): one table instead of raw 0x80...... values spread over
// runtime/src. Each constant is the PAL (RMCP01) address, as the rest of the runtime names them;
// MKW_ADDR(name) gives the address in the running region through guest_abi/guest_versions.inc (an address no
// region map covers fails to compile there, as MKW_GADDR does).
//
// What stays literal hex, on purpose:
// - Hook registrations, REGISTER_NATIVE_*(0x........, ...): the translator reads them as text
//   (Translator.Core GeneratedMarkers), and the hook's symbol name already carries the address.
// - Calls into the game, MKW_GUEST_FUNC/NEXT(........): Translator.Tests (GuestAddressTableTests) reads them as text
//   to check every one is a function entry in all three regions.
// - Comments that cite an address as evidence (often the USA one it was found at).
//
// Moved here file by file; the files done so far are listed in Q5. A name follows the game's (MAP.txt) or the
// community's name for the object; a global that holds a pointer is named for what it points to plus "Instance".
#include "guest_abi/guest_region.h"

#include <cstdint>

namespace mkw::addr {

// --- OS low memory (the same address in every region) --------------------------------------------------------------
inline constexpr uint32_t kOsLowMemory = 0x80000000;      // start of MEM1: OS low memory and globals
inline constexpr uint32_t kOsArenaLow = 0x80000030;       // u32 MEM1 arena low: the end of the program's static data
inline constexpr uint32_t kOsThreadListHead = 0x800000DC; // OSThread* first thread (os_internal.h kThreadListHeadAddr)
inline constexpr uint32_t kOsGlobalsEnd = 0x80004000;     // end of OS low memory and globals; static data follows
// The rest of the OS low-memory globals the runtime writes at boot (system_bridge.cpp), as a Wii's loader would:
inline constexpr uint32_t kOsDiscGameCode = 0x80000000;            // disc id: game code
inline constexpr uint32_t kOsDiscMakerCode = 0x80000004;           // disc id: maker code + disc number
inline constexpr uint32_t kOsLegacyMem1Size = 0x80000028;          // legacy MEM1 size
inline constexpr uint32_t kOsArenaHigh = 0x80000034;               // legacy MEM1 arena high
inline constexpr uint32_t kOsLegacySimulatedMem1Size = 0x800000F0; // legacy simulated MEM1 size
inline constexpr uint32_t kOsBusClock = 0x800000F8;                // __OSBusClock
inline constexpr uint32_t kOsCpuClock = 0x800000FC;                // __OSClock
inline constexpr uint32_t kRetroRewindRuntimeMarker = 0x800017D8;  // set by recomp runtimes for Retro Rewind
inline constexpr uint32_t kOsMem1PhysicalSize = 0x80003100;        // physical MEM1 size
inline constexpr uint32_t kOsMem1SimulatedSize = 0x80003104;       // simulated MEM1 size
inline constexpr uint32_t kOsMem1End = 0x80003108;                 // MEM1 end
inline constexpr uint32_t kOsMem1ArenaLow = 0x8000310C;            // MEM1 arena low
inline constexpr uint32_t kOsMem1ArenaHigh = 0x80003110;           // MEM1 arena high
inline constexpr uint32_t kOsMem2PhysicalSize = 0x80003118;        // physical MEM2 size
inline constexpr uint32_t kOsMem2SimulatedSize = 0x8000311C;       // simulated MEM2 size
inline constexpr uint32_t kOsMem2End = 0x80003120;                 // MEM2 end
inline constexpr uint32_t kOsMem2ArenaLow = 0x80003124;            // MEM2 arena low
inline constexpr uint32_t kOsMem2ArenaHigh = 0x80003128;           // MEM2 arena high
inline constexpr uint32_t kOsIpcBufferLow = 0x80003130;            // IPC buffer low
inline constexpr uint32_t kOsIpcBufferHigh = 0x80003134;           // IPC buffer high
inline constexpr uint32_t kOsHollywoodRevision = 0x80003138;       // Hollywood revision
inline constexpr uint32_t kOsIosVersion = 0x80003140;              // IOS version
inline constexpr uint32_t kOsIosDate = 0x80003144;                 // IOS build date
inline constexpr uint32_t kOsIosReservedLow = 0x80003148;          // IOS reserved low
inline constexpr uint32_t kOsIosReservedHigh = 0x8000314C;         // IOS reserved high
inline constexpr uint32_t kOsAppGameCode = 0x80003180;             // OS app game code
inline constexpr uint32_t kOsAppGameName = 0x80003194;             // OS app game name

// --- OS low memory used by the OS emulation (os_internal.h, dvd.cpp; same in every region) ---------------------------------
inline constexpr uint32_t kOsFstStart = 0x80000038;              // FST* (the disc file table the runtime builds)
inline constexpr uint32_t kOsFstSize = 0x8000003C;               // u32 FST size
inline constexpr uint32_t kOsPhysicalContext = 0x800000C0;       // OSContext* physical
inline constexpr uint32_t kOsInterruptMaskLo = 0x800000C4;       // u32 interrupt mask
inline constexpr uint32_t kOsInterruptMaskHi = 0x800000C8;       // u32 interrupt mask (user)
inline constexpr uint32_t kOsCurrentContext = 0x800000D4;        // OSContext* current
inline constexpr uint32_t kOsExceptionContext = 0x800000D8;      // OSContext* default exception context
inline constexpr uint32_t kOsThreadListTail = 0x800000E0;        // OSThread* last added thread
inline constexpr uint32_t kOsRunningContext = 0x800000E4;        // OSThread* running
inline constexpr uint32_t kOsInterruptHandlerTable = 0x80003040; // __OSInterruptHandler table (0x80 bytes)

// --- Singletons: globals holding the object's pointer (sInstance) -------------------------------------------------------
inline constexpr uint32_t kInputManagerInstance = 0x809BD70C;     // Input::Manager*
inline constexpr uint32_t kRacedataInstance = 0x809BD728;         // Racedata*
inline constexpr uint32_t kRaceinfoInstance = 0x809BD730;         // Raceinfo*
inline constexpr uint32_t kSaveManagerInstance = 0x809BD748;      // RKSYS::SaveManager* (licenses, VS rules)
inline constexpr uint32_t kKartObjectManagerInstance = 0x809C18F8; // KartObjectManager*
inline constexpr uint32_t kRaceCameraMgrInstance = 0x809C19B8;    // RaceCameraMgr*
inline constexpr uint32_t kSectionMgrInstance = 0x809C1E38;       // SectionMgr*
inline constexpr uint32_t kItemManagerInstance = 0x809C3618;      // Item::ItemManager*
inline constexpr uint32_t kItemSoundInstance = 0x809C283C;        // the item sound (BasicSound*), pan at +168
inline constexpr uint32_t kRaceRsarPlayerInstance = 0x809C2850;   // the race sound player; its +20 (u8) set: paused
inline constexpr uint32_t kRacerVoiceTableInstance = 0x809C4740;  // the racers' voice table (+16364 + racer * 4)

// --- Objects at a fixed address ------------------------------------------------------------------------------------------
inline constexpr uint32_t kCameraList = 0x809C1868;      // the race camera list (count at +4)
inline constexpr uint32_t kGameScreenVtable = 0x808B4C20; // GameScreen vtable; the race screen count is 0x30 below it

// --- Movie (THP) player state (task_thread.cpp) ---------------------------------------------------------------------------
inline constexpr uint32_t kThpInitialized = 0x809BECF0;      // u32 non-zero once the THP library is set up
inline constexpr uint32_t kThpPlayer = 0x809BEBA0;           // THP player: u32 open at +0, u8 flags at +4..+7
inline constexpr uint32_t kMovieAudioSystemTable = 0x8088FDB8; // u32 per MovieManager mode (+0xA8): THPPlayerPrepare's audio

// --- Static constructor tables (system_bridge.cpp runs them at boot) ------------------------------------------------------
inline constexpr uint32_t kDolCtorsStart = 0x80244DE0; // main.dol .ctors
inline constexpr uint32_t kDolCtorsEnd = 0x80244EA0;
inline constexpr uint32_t kRelCtorsStart = 0x8088F400; // StaticR.rel .ctors (the runtime runs them; there is no OSLink)
inline constexpr uint32_t kRelCtorsEnd = 0x8088F704;

// --- Game functions called through InvokeIndirectCpu (MKW_GUEST_FUNC keeps literal hex, see above) ----------------------
inline constexpr uint32_t kMovieManagerPrepareAsync = 0x80529D68; // MovieManager::PrepareAsync (also a task callback)
inline constexpr uint32_t kThpPlayerOpen = 0x80550CC0;           // THP::PlayerOpen
inline constexpr uint32_t kThpPlayerClose = 0x80550F48;          // THP::PlayerClose
inline constexpr uint32_t kThpPlayerCalcNeedMemory = 0x80550F9C; // THP::PlayerCalcNeedMemory
inline constexpr uint32_t kThpPlayerSetBuffer = 0x80551054;      // THP::PlayerSetBuffer
inline constexpr uint32_t kThpPlayerPrepare = 0x80551378;        // THP::PlayerPrepare
inline constexpr uint32_t kThpPlayerStop = 0x80551658;           // THP::PlayerStop
inline constexpr uint32_t kThpPlayerGetVideoInfo = 0x80551D38;   // THP::PlayerGetVideoInfo
inline constexpr uint32_t kOsSendMessage = 0x801A735C;           // OS::SendMessage
inline constexpr uint32_t kOsReceiveMessage = 0x801A7424;        // OS::ReceiveMessage
inline constexpr uint32_t kEggThreadRun = 0x8024373C;             // EGG::Thread::Run (a thread entry point)
inline constexpr uint32_t kIpcInit = 0x80192F7C;                // IPCInit
inline constexpr uint32_t kOsInitContext = 0x801A20BC;           // OS::InitContext
inline constexpr uint32_t kOsDefaultPowerCallback = 0x801ABC0C;  // OS::__DefaultPowerCallback
inline constexpr uint32_t kOsUnlockAllMutex = 0x801A8088;        // OS::__UnlockAllMutex
inline constexpr uint32_t kOsExitThread = 0x801AA0F0;            // OSExitThread (a new thread's return address)
inline constexpr uint32_t kThpVideoDecoder = 0x805529A8;         // THP::VideoDecoder (a thread entry point)
inline constexpr uint32_t kThpVideoDecoderOnMemory = 0x80552A74; // THP::VideoDecoderOnMemory (a thread entry point)
inline constexpr uint32_t kDvdFsInit = 0x8015DF1C;               // __DVDFSInit
inline constexpr uint32_t kIsfsOpenLib = 0x80169BCC;             // ISFS::OpenLib (nand_isfs.cpp's return address)
inline constexpr uint32_t kIpcSetBufferLo = 0x80193040;          // IPCSetBufferLo
inline constexpr uint32_t kIosCreateHeap = 0x801949B8;           // iosCreateHeap

// --- OS / SDK globals in the game's data (os_internal.h) -------------------------------------------------------------------
inline constexpr uint32_t kOsDefaultThreadContext = 0x80347498;     // the default thread's OSThread
inline constexpr uint32_t kOsThreadQueueArray = 0x803477B0;         // the run queues (0x100 bytes)
inline constexpr uint32_t kOsIdleThreadContext = 0x803478B0;        // the idle thread's OSThread
inline constexpr uint32_t kOsSwitchThreadCallbackPtr = 0x80385AE0;  // SwitchThreadCallback
inline constexpr uint32_t kOsAlarmQueue = 0x803868A0;               // AlarmQueue
inline constexpr uint32_t kOsInterruptHandlerTablePtr = 0x803868F8; // __OSInterruptHandler table pointer
inline constexpr uint32_t kOsSchedulerDisableCount = 0x80386918;    // OSDisableScheduler nesting count
inline constexpr uint32_t kOsReschedCounter = 0x8038691C;           // Reschedule counter
inline constexpr uint32_t kOsReschedPending = 0x80386920;           // RunQueueHint / reschedule pending
inline constexpr uint32_t kOsPowerHandlerActive = 0x80386940;   // power event handler registered
inline constexpr uint32_t kOsPowerCallbackPtr = 0x80386948;     // the registered power callback
inline constexpr uint32_t kStmInitialized = 0x80386934;         // STM initialized
inline constexpr uint32_t kStmImmediateHandle = 0x80386938;     // /dev/stm/immediate handle
inline constexpr uint32_t kStmEventHookHandle = 0x8038693C;     // /dev/stm/eventhook handle
inline constexpr uint32_t kOsSchedulerInitFlag = 0x80347130;    // non-zero once the scheduler globals are set up
inline constexpr uint32_t kOsThreadAttrSource = 0x80385AA8;      // the thread attribute block OSCreateThread copies

// --- DVD SDK globals (dvd.cpp: set as DVDInit and the finished cancel/reset would leave them) ------------------------------
inline constexpr uint32_t kDvdCommandQueue = 0x80343230;        // __DVDCommandQueue (WaitingQueue)
inline constexpr uint32_t kDvdContexts = 0x803434E0;            // the DVD command contexts
inline constexpr uint32_t kDvdCanceling = 0x80386664;           // Canceling
inline constexpr uint32_t kDvdResumeFromHere = 0x80386668;      // ResumeFromHere
inline constexpr uint32_t kDvdPausingFlag = 0x80386670;         // PausingFlag
inline constexpr uint32_t kDvdCancelAllSyncDone = 0x8038667C;   // DVDCancelAllSync complete
inline constexpr uint32_t kDvdInitCalled = 0x803866A0;          // u8 DVDInit called
inline constexpr uint32_t kDvdPrepareResetDone = 0x803866A8;    // __DVDPrepareReset complete
inline constexpr uint32_t kDvdExecutingBlock = 0x803866F0;      // executing command block
inline constexpr uint32_t kDvdCurrentContextIndex = 0x80386720; // current context index
inline constexpr uint32_t kDvdContextsInitialized = 0x80386724; // u8 contexts initialized
inline constexpr uint32_t kDvdLowInitCalled = 0x80386725;       // u8 DVDLowInit called

// --- ISFS / IPC globals (nand_isfs.cpp) ------------------------------------------------------------------------------------
inline constexpr uint32_t kIsfsFd = 0x80385920;              // __ISFS_fd
inline constexpr uint32_t kIsfsPath = 0x80385928;            // __ISFS_path ("/dev/fs")
inline constexpr uint32_t kIsfsHeapInitialized = 0x80386770; // ISFS heap created flag
inline constexpr uint32_t kIsfsHeapBase = 0x80386774;        // ISFS heap base
inline constexpr uint32_t kIpcArenaLo = 0x8038677C;          // __IPCArenaLo
inline constexpr uint32_t kIpcArenaHi = 0x80386780;          // __IPCArenaHi
inline constexpr uint32_t kIsfsHeapHandle = 0x80386784;      // ISFS heap handle
inline constexpr uint32_t kIpcBufferLo = 0x803867EC;         // IPC buffer window, low
inline constexpr uint32_t kIpcBufferHi = 0x803867F0;         // IPC buffer window, high

// --- AX / DSP globals and callbacks (ax_internal.h) ------------------------------------------------------------------------
inline constexpr uint32_t kAxDspInitCallback = 0x80126948;    // __AXDSPInitCallback
inline constexpr uint32_t kAxDspResumeCallback = 0x80126954;  // __AXDSPResumeCallback
inline constexpr uint32_t kAxDspDoneCallback = 0x801269A8;    // __AXDSPDoneCallback: done flag = 1, OSWakeupThread (MAP.txt mislabels it __AXDSPRequestCallback)
inline constexpr uint32_t kAxDspRequestCallback = 0x801269B8; // __AXDSPRequestCallback: an empty function (blr); unnamed in MAP.txt
inline constexpr uint32_t kAxIramMmem = 0x8027F820;           // AX microcode IRAM image
inline constexpr uint32_t kAxDspTask = 0x802F81A0;            // the AX DSP task
inline constexpr uint32_t kAxDramMmem = 0x802F8200;           // AX microcode DRAM image
inline constexpr uint32_t kDspInitialized = 0x80386608;       // DSP initialized flag
inline constexpr uint32_t kDspAssertPending = 0x80386610;     // DSP assert (rude) task pending
inline constexpr uint32_t kDspAssertTask = 0x80386614;        // DSP assert (rude) task
inline constexpr uint32_t kDspCurrentTask = 0x8038661C;       // DSP current task
inline constexpr uint32_t kDspFirstTask = 0x80386620;         // DSP first task
inline constexpr uint32_t kDspRunningTask = 0x80386624;       // DSP running task

// --- AI / AX globals (audio.cpp) -------------------------------------------------------------------------------------------
inline constexpr uint32_t kAiInitialized = 0x80386448;         // AI initialized flag
inline constexpr uint32_t kAiCallbackBusy = 0x8038644C;        // AI DMA callback running
inline constexpr uint32_t kAiCallbackStackSwitch = 0x8038647C; // AI callback stack switch
inline constexpr uint32_t kAiDmaCallback = 0x80386480;         // AI DMA callback
inline constexpr uint32_t kAxPb = 0x80386590;                  // __AXPB (the voice parameter blocks)
inline constexpr uint32_t kAxMaxVoices = 0x8038659C;           // __AXMaxVoices

// --- AX output DSP setup (ax_mix.cpp: __AXOutInitDSP's values and flags) ---------------------------------------------------
inline constexpr uint32_t kAxOutDspInitVector = 0x80385800;   // u16 DSP init vector
inline constexpr uint32_t kAxOutDspResumeVector = 0x80385802; // u16 DSP resume vector
inline constexpr uint32_t kAxOutUcodeLength = 0x80385804;     // u16 microcode length
inline constexpr uint32_t kAxOutDspDone = 0x80386524;         // __AXDSPDoneFlag (done callback sets it)
inline constexpr uint32_t kAxOutDspInitialized = 0x80386528;  // __AXDSPInitFlag

// --- AX effects constants (ax_effects.cpp: .sdata2 floats the reverb loads through r2) -------------------------------------
inline constexpr uint32_t kAxfxOne = 0x80388588;             // f32 1.0
inline constexpr uint32_t kAxfxReverbSendScale = 0x8038858C; // f32 0.6 send pre-scale

// --- SC (system config) data (sc.cpp) --------------------------------------------------------------------------------------
inline constexpr uint32_t kScProductAreaTable = 0x8029CEB0;       // SCGetProductArea's area names
inline constexpr uint32_t kScProductGameRegionTable = 0x8029CEF8; // SCGetProductGameRegion's region names
inline constexpr uint32_t kScProductCode = 0x803869E0;            // the six-byte CODE value SC stores

// --- Game functions used as values (not called) --------------------------------------------------------------------------
// deterministic_clock.cpp: each salts the clock of the function it stands for with its PAL address.
inline constexpr uint32_t kMiiHeadsModelInit = 0x807DC048;  // MiiHeadsModel::Init
inline constexpr uint32_t kRflMiddleDbRandom0 = 0x800C99B0; // RFL middle-DB random (unnamed in MAP.txt)
inline constexpr uint32_t kRflMiddleDbRandom1 = 0x800C9B00;
inline constexpr uint32_t kRflMiddleDbRandom2 = 0x800CA520;
inline constexpr uint32_t kRflMiddleDbRandom3 = 0x800CA660;

} // namespace mkw::addr

// The running region's address for a name in mkw::addr.
#define MKW_ADDR(name) (::GuestRegion::Address<::mkw::addr::name>())
