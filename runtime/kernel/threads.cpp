// Guest threads on host fibers + exception (interrupt) delivery.
#include "threads.h"
#include "memory.h"
#include "scheduler.h"
#include "../cpu/cpu.h"
#include "../hw/hw.h"
#include "../log.h"
#include "../game_addrs.h"
#include "../platform/fiber.h"

#include <algorithm>
#include <atomic>
#include <unordered_map>
#include <vector>

GuestThread* g_curThread = nullptr;
static GuestThread s_mainThread;
static std::unordered_map<uint32_t, GuestThread*> s_byContext;
static std::vector<GuestThread*> s_graveyard;

// OS globals in low memory (the same in every release)
static constexpr uint32_t ADDR_OS_CURRENT_THREAD = 0x800000E4;
static constexpr uint32_t ADDR_OS_CURRENT_CONTEXT = 0x800000D4;

static constexpr size_t FIBER_STACK = 256 * 1024 * 1024;

// ------------------------------------------------------------- context helpers
static void LoadCtxFromGuest(PPCContext& c, uint32_t oc)
{
    for (int i = 0; i < 32; i++) c.r[i] = Read32(oc + 4 * i);
    ppc_set_cr(c, Read32(oc + 0x80));
    c.lr = Read32(oc + 0x84);
    c.ctr = Read32(oc + 0x88);
    ppc_set_xer(c, Read32(oc + 0x8C));
    for (int i = 0; i < 32; i++) c.f[i].u64 = Read64(oc + 0x90 + 8 * i);
    c.fpscr = Read32(oc + 0x194);
    c.srr0 = Read32(oc + 0x198);
    c.srr1 = Read32(oc + 0x19C);
    for (int i = 0; i < 8; i++) c.gqr[i] = Read32(oc + 0x1A4 + 4 * i);
    for (int i = 0; i < 32; i++)
    {
        uint64_t b = Read64(oc + 0x1C8 + 8 * i);
        memcpy(&c.f[i].ps1, &b, 8);
    }
    c.msr = c.srr1;
}

static void SaveCtxToGuest(const PPCContext& c, uint32_t oc, uint32_t srr0)
{
    for (int i = 0; i < 32; i++) Write32(oc + 4 * i, c.r[i]);
    Write32(oc + 0x80, ppc_get_cr(const_cast<PPCContext&>(c)));
    Write32(oc + 0x84, c.lr);
    Write32(oc + 0x88, c.ctr);
    Write32(oc + 0x8C, ppc_get_xer(const_cast<PPCContext&>(c)));
    Write32(oc + 0x198, srr0);
    Write32(oc + 0x19C, c.msr);
}

// ------------------------------------------------------------- fibers
extern bool g_irqDeferred;
static void SwitchTo(GuestThread* t)
{
    // the resumed thread may run with interrupts enabled: let it see deferred ones
    if (g_irqDeferred) g_ppcIrqPending = 1;
    GuestThread* self = g_curThread;
    g_curThread = t;
    Fiber_Switch(t->fiber);
    // resumed: whoever switched to us set g_curThread = self
    g_curThread = self;
    for (GuestThread* d : s_graveyard)
    {
        if (d != self && d->fiber)
        {
            Fiber_Delete(d->fiber);
            delete d;
        }
    }
    s_graveyard.erase(std::remove_if(s_graveyard.begin(), s_graveyard.end(), [&](GuestThread* d) { return d != self; }), s_graveyard.end());
}

static void ThreadFiberProc(void* param)
{
    GuestThread* t = (GuestThread*)param;
    g_curThread = t;
    LOG_INFO("guest thread start: ctx={:08x} entry={:08x} sp={:08x}", t->osContext, t->entry, t->ctx.r[1]);
    t->ctx.lr = t->exitLr;
    // entry may be outside the recompiled image (e.g. the HOME menu RSO module),
    // in which case the interpreter runs it
    ppc_call_indirect(t->ctx, g_base, t->entry);
    PPCFunc ex = ppc_lookup(t->exitLr);
    if (ex) ex(t->ctx, g_base);
    FATAL("guest thread {:08x} returned past its exit function", t->osContext);
}

static GuestThread* CreateFromContext(uint32_t oc)
{
    GuestThread* t = new GuestThread();
    LoadCtxFromGuest(t->ctx, oc);
    t->osContext = oc;
    t->entry = t->ctx.srr0;
    t->exitLr = t->ctx.lr;
    t->fiber = Fiber_Create(FIBER_STACK, ThreadFiberProc, t);
    if (!t->fiber) FATAL("cannot create a fiber for guest thread {:08x}", oc);
    s_byContext[oc] = t;
    return t;
}

// ------------------------------------------------------------- HLE: context primitives
// OSSaveContext(OSContext*) -> 0 now; "returns 1" later via fiber resumption.
PPC_OVERRIDE(OSSaveContext)
{
    uint32_t oc = ctx.r[3];
    PPC_ORIGINAL(OSSaveContext);
    auto it = s_byContext.find(oc);
    if (it != s_byContext.end() && it->second != g_curThread)
    {
        // context re-bound to this fiber
        it->second->osContext = 0;
    }
    s_byContext[oc] = g_curThread;
    g_curThread->osContext = oc;
}

// OSLoadContext(OSContext*) -- never returns on hardware.
PPC_OVERRIDE(OSLoadContext)
{
    uint32_t oc = ctx.r[3];
    GuestThread* self = g_curThread;
    if (self->irqDepth > 0 && oc == self->irqContext[self->irqDepth - 1])
    {
        // returning from the exception: the real OSLoadContext clears the context's
        // "saved by an exception" flag. Left set, the OS's scheduler would later skip
        // OSSaveContext for this thread (it takes the flag to mean the registers are
        // already saved) and the thread's fiber would lose its context.
        Write16(oc + 0x1A2, Read16(oc + 0x1A2) & ~2);
        longjmp(*self->irqJmp[self->irqDepth - 1], 1);
    }

    GuestThread* target;
    auto it = s_byContext.find(oc);
    // Inside a game's own exception vector, a context no thread owns whose SRR0 is the
    // interrupted address: the vector saved the interrupted registers in the OS's current
    // context and loads them back to return. That context needn't be a thread's: an
    // interrupt handler makes one on its stack current (OSClearContext, OSSetCurrentContext),
    // and Call of Duty 2's page-fault vector ran while one was. Taken for a new thread, the
    // rest of the interrupted function ran on a fiber of its own and the interrupted one
    // never went on (the main thread was left in the idle loop with interrupts off).
    if (it == s_byContext.end() && self->irqDepth > 0 && self->irqVecRet[self->irqDepth - 1] &&
        (Read32(oc + 0x198) | 0x80000000) == self->irqVecRet[self->irqDepth - 1])
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            LOG_INFO("exception: the game's vector returns through context {:08x}, no thread's (to {:08x})", oc,
                     Read32(oc + 0x198));
        }
        PPC_ORIGINAL(OSLoadContext);   // its rfi ends the exception (Threads_VectorReturn)
        return;
    }
    if (it != s_byContext.end())
        target = it->second;
    else
        target = CreateFromContext(oc);

    if (target == self)
    {
        // Inside a game's own exception vector (a page fault): its handler saved the
        // interrupted registers in this thread's context and loads them back to return (Call
        // of Duty 2's DSI handler). The real OSLoadContext restores them and its rfi goes back
        // to the interrupted address, which ends the exception (Threads_VectorReturn).
        // Returning to the caller instead ran its "b OSLoadContext" again, forever.
        // (only a game's vector: irqVecRet is its interrupted address, 0 for the OS's path)
        if (self->irqDepth > 0 && self->irqVecRet[self->irqDepth - 1] && (Read16(oc + 0x1A2) & 2))
        {
            PPC_ORIGINAL(OSLoadContext);
            return;
        }
        // Resuming our own saved context: the caller (SelectThread) simply returns.
        return;
    }
    SwitchTo(target);
}

// OSInitContext(OSContext*, pc, sp): a context is being (re)initialised for a new thread.
PPC_OVERRIDE(OSInitContext)
{
    uint32_t oc = ctx.r[3];
    auto it = s_byContext.find(oc);
    if (it != s_byContext.end())
    {
        GuestThread* old = it->second;
        s_byContext.erase(it);
        if (old != g_curThread && old != &s_mainThread)
        {
            old->dead = true;
            s_graveyard.push_back(old);
        }
    }
    PPC_ORIGINAL(OSInitContext);
}

// OSEnableInterrupts: when called with no current thread we are in the scheduler's
// idle loop -- block the host thread until something can wake the guest.
PPC_OVERRIDE(OSEnableInterrupts)
{
    // Not inside an interrupt handler, though: one that arrived in the idle loop also runs
    // with no current thread, and MusyX's audio handler (Batman: Dark Tomorrow) turns
    // interrupts back on in the middle of its work; it must carry on, not sleep.
    if (Read32(ADDR_OS_CURRENT_THREAD) == 0 && g_curThread->irqDepth == 0)
        Sched_IdleWait();
    PPC_ORIGINAL(OSEnableInterrupts);
}

// ------------------------------------------------------------- a game's own stack switch
// Some games run tasks as coroutines with a small assembly routine of their own instead of
// OS threads (Dragon Ball Z: Sagas' task system). GameFiberSwitch(to, from) pushes the
// callee-saved registers (r14-r31, f14-f31, CR, LR) in a 232-byte frame on the current
// stack, stores that stack pointer at from+4, then loads to+4 as the stack pointer, pops the
// same frame from it and returns ("blr") to the LR it held. GameFiberJump(to) is its second
// half: the current stack is abandoned. A new task's frame is made by the game with the
// task's entry point as its LR; r3 (to) is left as it was, so a new task starts with r3 =
// its own context.
// Recompiled, that "blr" to another stack's return address can't work: native code returns
// to its own caller, which then ran on with the other task's registers and stack (DBZ
// called a task's update with a null object and faulted at 0x1A8). Here each task gets a
// host fiber of its own, like an OS thread does. All of a guest thread's tasks share its
// PPCContext: a task parked by GameFiberSwitch keeps a copy, put back when it resumes.
namespace
{
struct ParkedFiber
{
    void* host;              // the host fiber that called GameFiberSwitch
    GuestThread* thread;     // the guest thread it ran on
    PPCContext regs;         // its registers then (the switch's own return is the resume point)
};
struct FreshFiber
{
    uint32_t to;             // the task context whose +4 holds the new stack's frame
    GuestThread* thread;
};
}
static std::unordered_map<uint32_t, ParkedFiber> s_parkedFibers;   // by the context it saved into
static std::vector<void*> s_abandonedFibers;                       // left by GameFiberJump
static void* s_mainHostFiber = nullptr;                            // the program's thread, as a fiber

// Deletes the host fibers GameFiberJump left behind (not the one running).
static void FreeAbandonedFibers(void* running)
{
    for (void* f : s_abandonedFibers)
        if (f != running) Fiber_Delete(f);
    std::erase_if(s_abandonedFibers, [&](void* f) { return f != running; });
}

// A new task's host fiber: pops the game-made frame at Read32(to+4) like the routine's
// second half, then calls the task's entry (that frame's LR) with r3 = to.
static void FreshFiberProc(void* param)
{
    FreshFiber start = *(FreshFiber*)param;
    delete (FreshFiber*)param;
    FreeAbandonedFibers(start.thread->fiber);
    PPCContext& c = start.thread->ctx;
    uint32_t sp = Read32(start.to + 4);
    for (int i = 14; i < 32; i++) c.r[i] = Read32(sp + 156 + 4 * (i - 14));
    for (int i = 14; i < 32; i++) c.f[i].u64 = Read64(sp + 16 + 8 * (i - 14));
    ppc_set_cr(c, Read32(sp + 8));
    uint32_t entry = Read32(sp + 4);
    c.r[1] = sp + 232;
    c.r[3] = start.to;
    c.lr = 0;   // the task never returns: it ends with GameFiberJump
    ppc_call_indirect(c, g_base, entry);
    FATAL("game task {:08x} (entry {:08x}) returned", start.to, entry);
}

// Makes the task saved in context `to` run: resumes its parked fiber, or starts a new one.
// The current fiber must already be parked or abandoned. Returns when the current one is
// resumed (a parked one; an abandoned one never is).
static void GoToGameFiber(PPCContext& ctx, uint32_t to)
{
    GuestThread* self = g_curThread;
    void* target;
    auto it = s_parkedFibers.find(to);
    if (it != s_parkedFibers.end())
    {
        if (it->second.thread != self)
            FATAL("game task switch to {:08x}: it was parked by another thread", to);
        target = it->second.host;
        ctx = it->second.regs;   // the parked task's registers, as the frame pop restores them
        ctx.r[3] = to;           // (r3 isn't in the frame: it still holds "to")
        s_parkedFibers.erase(it);
    }
    else
    {
        if (!Read32(to + 4)) FATAL("game task switch to {:08x}: no stack saved there", to);
        target = Fiber_Create(FIBER_STACK, FreshFiberProc, new FreshFiber{to, self});
        if (!target) FATAL("cannot create a fiber for game task {:08x}", to);
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            LOG_INFO("game task switch: the game runs tasks on stacks of its own (first: {:08x}, entry {:08x})", to,
                     Read32(Read32(to + 4) + 4));
        }
    }
    void* me = self->fiber;
    self->fiber = target;   // a thread switch back to this guest thread resumes the task
    Fiber_Switch(target);
    // resumed (we were parked): the resumer put our registers back and self->fiber = us
    FreeAbandonedFibers(me);
}

// GameFiberSwitch(to, from): park this task in `from`, run the one in `to`.
PPC_OVERRIDE(GameFiberSwitch)
{
    uint32_t to = ctx.r[3], from = ctx.r[4];
    // the frame the game's routine pushes (a later GameFiberJump/new task may read it)
    uint32_t sp = ctx.r[1] - 232;
    for (int i = 14; i < 32; i++) Write32(sp + 156 + 4 * (i - 14), ctx.r[i]);
    for (int i = 14; i < 32; i++) Write64(sp + 16 + 8 * (i - 14), ctx.f[i].u64);
    Write32(sp + 4, ctx.lr);
    Write32(sp + 8, ppc_get_cr(ctx));
    Write32(from + 4, sp);
    s_parkedFibers[from] = ParkedFiber{g_curThread->fiber, g_curThread, ctx};
    GoToGameFiber(ctx, to);
}

// GameFiberJump(to): leave this task for good and run the one in `to`.
PPC_OVERRIDE(GameFiberJump)
{
    // (never the program's own thread: deleting the fiber it was turned into would end it)
    if (g_curThread->fiber != s_mainHostFiber) s_abandonedFibers.push_back(g_curThread->fiber);
    GoToGameFiber(ctx, ctx.r[3]);
    FATAL("game task resumed after it jumped away");
}

// ------------------------------------------------------------- exceptions
uint32_t g_excCount[16];

// A game that put its own code in an exception vector (0x80000000 + 0x100 * (exception + 1))
// instead of the OS's: the paging games' DSI handlers (TimeSplitters: Future Perfect copies
// 256 bytes of its main.dol to 0x80000300). The OS's own vector (it jumps through the
// handler table) goes through the table as before. Only the page faults (DSI 2, ISI 3) and
// the decrementer (8: NFS Most Wanted's timer) look; the other vectors always go through
// the OS's table. Returns the address to run: 0 for the OS's vector, the target of a branch
// put over the vector's start, or the vector itself (run in the interpreter).
static uint32_t GameVector(uint32_t exc)
{
    if (exc != 2 && exc != 3 && exc != 8) return 0;
    uint32_t vec = 0x80000000u + 0x100 * (exc + 1);   // the OS numbers them from 0x100 (reset)
    // the vector's first 32 instructions: what it was last time decides it (an OS vector and
    // a game's can share their first several instructions)
    uint32_t w[32];
    for (int i = 0; i < 32; i++) w[i] = Read32(vec + 4 * i);
    if (w[0] == 0) return 0;
    static uint32_t cachedWords[16][32], cached[16];
    static bool known[16];
    if (known[exc] && !memcmp(w, cachedWords[exc], sizeof(w))) return cached[exc];
    known[exc] = true;
    memcpy(cachedWords[exc], w, sizeof(w));
    cached[exc] = 0;
    // The OS's vector saves a few registers and jumps through its handler table
    // (lwz rX,0x3000(rY): OSExceptionTable at 0x80003000). A game's own vector doesn't:
    // NFS Most Wanted's decrementer vector starts like the OS's but jumps to its own code.
    // The vector ends at an rfi that no branch skips: the OS's has an rfi before its table
    // lookup too (for an unrecoverable exception), jumped over by a bne. What follows the end
    // is left over (EA's 0x88-byte copy leaves the rest of the OS's vector behind it).
    // (A branch over the first instruction makes it the game's whatever follows: checked
    // below, before this scan, which would find the OS's lookup left behind it.)
    if ((w[0] & 0xFC000003) == 0x48000000)
    {
        // a branch put over the vector's first instruction (Call of Duty 2: b to its handler,
        // which starts in the middle of a function)
        int32_t disp = (int32_t)(w[0] << 6) >> 6;
        cached[exc] = vec + (uint32_t)(disp & ~3);
        LOG_INFO("exception {}: the game's vector branches to {:08x}{}", exc, cached[exc],
                 ppc_lookup(cached[exc]) ? "" : " (not recompiled: interpreted)");
        return cached[exc];
    }
    uint32_t skipTo = 0;   // the furthest a conditional branch so far jumps to
    uint32_t len = 64;     // the vector's instructions, up to its end
    bool leaves = false;   // a relative branch out of the vector (means something else when moved)
    for (uint32_t i = 0; i < 64; i++)
    {
        uint32_t ins = Read32(vec + 4 * i), op = ins >> 26, here = vec + 4 * i;
        if ((ins & 0xFC00FFFF) == 0x80003000) return 0;   // the OS's vector
        uint32_t target = 0;
        if (op == 16 && !(ins & 2)) target = here + (uint32_t)(int32_t)(int16_t)(ins & 0xFFFC);   // bc
        if (op == 18 && !(ins & 2)) target = here + (uint32_t)((int32_t)(ins << 6) >> 6 & ~3);    // b
        if (op == 16 && target) skipTo = std::max(skipTo, target);
        if (target && (target < vec || target >= vec + 0x100)) leaves = true;
        if (ins == 0x4C000064 && skipTo <= here) { len = i + 1; break; }   // rfi: the vector's end
    }
    // Its original in main.dol, recompiled, when the copy is the same code: the same
    // instructions up to its end and no relative branch out of it (one would go somewhere
    // else from the copy's address). Otherwise the copy runs where it is, interpreted.
    if (!leaves)
        for (uint32_t a = 0x80003100; a + 4 * len <= 0x80000000u + MEM1_SIZE; a += 4)
        {
            if (Read32(a) != w[0]) continue;
            bool same = true;
            for (uint32_t i = 1; i < len && same; i++) same = Read32(a + 4 * i) == Read32(vec + 4 * i);
            if (same && ppc_lookup(a))
            {
                LOG_INFO("exception {}: the game's own vector, recompiled at {:08x}", exc, a);
                return cached[exc] = a;
            }
        }
    LOG_INFO("exception {}: the game's own vector ({:08x} {:08x} ...) runs in the interpreter", exc, w[0], w[1]);
    return cached[exc] = vec;
}

// Runs the game's own vector for exc if it has one (GameVector); false if it hasn't. srr0:
// the address the exception is about (an ISI's), or 0 for the interrupted code's return
// address; srr1Bits: the cause bits the hardware puts in SRR1 (an ISI's "no page").
static bool TakeGameVector(PPCContext& ctx, uint8_t* base, uint32_t exc, uint32_t srr0, uint32_t srr1Bits)
{
    uint32_t vector = GameVector(exc);
    if (!vector) return false;
    // the game's vector code runs like the hardware starts it: interrupted address and MSR
    // in SRR0/SRR1, then real mode (translation, interrupts off). It returns with rfi to the
    // return address (cpu.cpp ppc_rfi: srr0 == lr returns here).
    GuestThread* t = g_curThread;
    PPCContext saved = ctx;
    int depth = t->irqDepth++;
    if (depth >= 8) FATAL("exception nesting too deep");
    ctx.srr0 = srr0 ? srr0 : saved.lr;
    ctx.srr1 = (saved.msr & 0x87C0FFFF) | srr1Bits;
    // A vector that saves the registers in the OS's current context and ends in the OS's
    // way (OSLoadContext of that context; NFS Most Wanted's) returns here like an OS
    // handler does: the OSLoadContext override jumps back.
    // Only the decrementer's: the page-fault vectors return with their own rfi, and a pager
    // that saves and loads the current context for itself (Star Wars: The Clone Wars) must
    // not be cut short by that.
    uint32_t context = exc == 8 ? Read32(ADDR_OS_CURRENT_CONTEXT) : 0;
    if (context && !s_byContext.count(context))
    {
        s_byContext[context] = t;
        t->osContext = context;
    }
    jmp_buf jb;
    t->irqContext[depth] = context;
    t->irqJmp[depth] = &jb;
    // its rfi back to the interrupted code ends it, whatever lr holds by then (the vector's
    // code and the handlers it calls change lr): Threads_VectorReturn
    t->irqVecRet[depth] = saved.lr | 0x80000000;
    if (setjmp(jb) == 0)
    {
        ctx.msr &= ~(MSR_EE | 0x4000 /*PR*/ | 0x0400 /*SE*/ | 0x0100 /*FE1*/ | 0x0800 /*FE0*/ | 0x30 /*IR, DR*/);
        if (PPCFunc f = ppc_lookup(vector))
            f(ctx, base);
        else
            Interp_RunVector(ctx, base, vector);   // the copy itself, or a branch into a function
    }
    g_curThread->irqDepth = depth;
    if (exc == 8)
    {
        // the decrementer: its handler may switch threads (OSLoadContext of another one, and
        // an rfi there), which the host thread can't follow, so this thread goes on as it was.
        // Only the segment registers stay as the vector left them (they aren't a thread's)
        uint32_t sr[16];
        memcpy(sr, ctx.sr, sizeof sr);
        ctx = saved;
        memcpy(ctx.sr, sr, sizeof sr);
    }
    else if ((ctx.msr & 0x30) != 0x30)
        // a DSI or ISI: the registers are what the vector left, as on the hardware (an rfi
        // only restores the address and the MSR; the vector restores the rest itself, and a
        // handler can answer in them). The MSR comes back from SRR1 with the rfi; a vector
        // that went back with a branch instead still has translation off: its old MSR
        ctx.msr = saved.msr;
    return true;
}

void Threads_VectorReturn(uint32_t target)
{
    GuestThread* t = g_curThread;
    if (t->irqDepth > 0 && t->irqVecRet[t->irqDepth - 1] && target == t->irqVecRet[t->irqDepth - 1])
        longjmp(*t->irqJmp[t->irqDepth - 1], 1);
}

// A call to an address with no code (an ISI on the hardware): Star Wars: The Clone Wars calls
// address 1 on purpose, right after putting its own code in the ISI vector, whose handler
// does the work and returns to the caller. True if the game had a vector for it.
bool Threads_TakeISI(PPCContext& ctx, uint8_t* base, uint32_t addr)
{
    g_excCount[3]++;
    return TakeGameVector(ctx, base, 3, addr, 0x40000000);
}

static void TakeException(PPCContext& ctx, uint8_t* base, uint32_t exc)
{
    g_excCount[exc & 15]++;
    GuestThread* t = g_curThread;
    if (TakeGameVector(ctx, base, exc, 0, 0)) return;
    // OSExceptionTable is the SDK's pointer to the handler table, which its OS always puts at
    // 0x80003000 (OSPhysicalToCached(0x3000)). A recipe made on the player's PC may not have
    // found the pointer (Batman: Vengeance): use that address then, not low memory at 0
    // (which holds the disc ID: "GBVE" was taken for a handler table and the game crashed).
    uint32_t tableAddr = GameAddr(GA::OSExceptionTable);
    uint32_t table = tableAddr ? Read32(tableAddr) : 0x80003000;
    uint32_t handler = table ? Read32(table + 4 * exc) : 0;
    uint32_t context = Read32(ADDR_OS_CURRENT_CONTEXT);
    if (!handler || !context)
    {
        // nothing runs, so a pending interrupt would be retried forever: say so once
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            LOG_WARN("exception {} not taken: handler {:08x} (table {:08x}), current context {:08x}, "
                     "interrupt depth {}, lr {:08x}", exc, handler, table, context, t->irqDepth, ctx.lr);
        }
        return;
    }
    if (t->irqDepth >= 8)
        FATAL("exception nesting too deep");

    PPCContext saved = ctx;
    // the OS's current context is this thread's: a thread interrupted before it ever went
    // through OSSaveContext (a GameCube game's main thread can be) is bound to it here, so
    // a later OSLoadContext of it resumes this fiber instead of starting a new one
    if (!s_byContext.count(context))
    {
        s_byContext[context] = t;
        t->osContext = context;
    }
    SaveCtxToGuest(ctx, context, ctx.lr);
    Write16(context + 0x1A2, Read16(context + 0x1A2) | 2);

    jmp_buf jb;
    int depth = t->irqDepth++;
    t->irqContext[depth] = context;
    t->irqJmp[depth] = &jb;
    t->irqVecRet[depth] = 0;   // (the OS's handler returns through OSLoadContext)
    if (setjmp(jb) == 0)
    {
        ctx.srr0 = saved.lr;
        ctx.srr1 = saved.msr;
        ctx.msr &= ~(MSR_EE | 0x4000 /*PR*/ | 0x0400 /*SE*/ | 0x0100 /*FE1*/ | 0x0800 /*FE0*/);
        ctx.r[3] = exc;
        ctx.r[4] = context;
        PPCFunc f = ppc_lookup(handler);
        // The OS's default handler (OSDefaultExceptionHandler, what the table holds for a DSI
        // until a game sets its own: the game's handler is then reached through its
        // OSSetErrorHandler) is entered one instruction past its start, which is a nop. Its
        // function starts at that nop, so run it from there.
        if (!f && Read32(handler - 4) == 0x60000000) f = ppc_lookup(handler - 4);
        if (!f) FATAL("exception handler {:08x} unknown", handler);
        f(ctx, base);
    }
    g_curThread->irqDepth = depth;
    ctx = saved;
}

// An exception the CPU code raises itself (a DSI from the paging games' address
// translation, cpu/cpu.cpp ppc_mmu_translate): the game's handler runs now, and returns here.
void Threads_TakeException(PPCContext& ctx, uint8_t* base, uint32_t exc) { TakeException(ctx, base, exc); }

void Cpu_PauseIfRequested();
std::atomic<uint64_t> g_lastIrqCheckTb{ 0 };   // last interrupt poll (BKR_IRQ_STALLS diagnostics)
bool g_irqDeferred = false;   // an interrupt arrived while MSR[EE] was off
extern "C" void ppc_check_irq(PPCContext& ctx, uint8_t* base)
{
    g_lastIrqCheckTb.store(Timebase_Now(), std::memory_order_relaxed);
    Cpu_PauseIfRequested();
    uint32_t taken = 0;   // interrupts delivered in this call: a stuck one shows as a storm
    for (;;)
    {
        if (++taken == 100000)
        {
            static int storms = 0;
            if (storms++ < 3)
                LOG_WARN("interrupt storm: 100000 interrupts in a row; PI cause {:08x} mask {:08x}, DSP control {:04x}, "
                         "VI DI0 {:04x} DI1 {:04x}, lr {:08x}", PI_Read32(0x00), PI_Read32(0x04), DSP_Read16(0x0A),
                         VI_Read16(0x30), VI_Read16(0x34), ctx.lr);
        }
        g_ppcIrqPending = 0;
        Sched_RunDue();
        if (!(ctx.msr & MSR_EE))
        {
            // Interrupts are disabled: remember it and stop polling on every loop
            // back-edge (a cache-flush loop inside a disc-completion handler spent
            // milliseconds here, delaying audio). Re-enabling interrupts (mtmsr) or a
            // thread switch delivers it; the timer thread re-raises for new events.
            if (Dec_Expired() || HW_PIInterruptPending())
                g_irqDeferred = true;
            return;
        }
        if (HW_PIInterruptPending())
        {
            TakeException(ctx, base, EXC_EXTERNAL);
            continue;
        }
        if (Dec_Expired())
        {
            Dec_Ack();
            // a decrementer firing hundreds of thousands of times means the game keeps
            // setting it to (nearly) now: say what it last wrote and from where
            static uint64_t decs = 0;
            if (++decs % 500000 == 0 && decs <= 1500000)
                LOG_WARN("decrementer: {} exceptions so far; last set to {:08x} from {:08x}", decs, g_lastDecWrite,
                         g_lastDecWriteLr);
            TakeException(ctx, base, EXC_DECREMENTER);
            continue;
        }
        return;
    }
}

void Irq_Update()
{
    if (HW_PIInterruptPending() || Dec_Expired())
    {
        g_ppcIrqPending = 1;
        Sched_WakeIdle();
    }
}

// ------------------------------------------------------------- boot
void Threads_Init()
{
    s_mainThread.fiber = s_mainHostFiber = Fiber_FromThread();
    strcpy_s(s_mainThread.name, "main");
    g_curThread = &s_mainThread;
}

void Threads_RunMain(uint32_t entry)
{
    PPCContext& ctx = s_mainThread.ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.msr = 0x00002032;   // FP | IR | DR | RI
    ctx.r[1] = 0x816FFFF0;   // (the HID registers are the CPU's: cpu.cpp)
    PPCFunc f = ppc_lookup(entry);
    if (!f) FATAL("entry point {:08x} not found", entry);
    LOG_INFO("jumping to entry point {:08x}", entry);
    f(ctx, g_base);
    FATAL("entry point returned");
}
