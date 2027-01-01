// What Renode's nRF52840 lacks and what stands around it on a T1000-E
// (v0.1.264): enough for the tracker's program to run as on the device.
using System;
using System.Collections.Generic;
using System.Linq;
using Antmicro.Renode.Core;
using Antmicro.Renode.Logging;
using Antmicro.Renode.Peripherals;
using Antmicro.Renode.Peripherals.Bus;
using Antmicro.Renode.Peripherals.SPI;
using Antmicro.Renode.Peripherals.Miscellaneous;
using Antmicro.Renode.Peripherals.Timers;
using Antmicro.Renode.Peripherals.Wireless;
using Antmicro.Renode.Time;

namespace Antmicro.Renode.Peripherals.Meshable
{
    // Clocks and power. What a restart leaves alone stays: GPREGRET and why it began.
    public class Power : IDoubleWordPeripheral, IKnownSize
    {
        public long Size => 0x1000;
        public bool Cable { get; set; }
        public uint Reasons { get; set; }
        public uint Keep { get; set; }      // GPREGRET: 0x57 opens the drive
        public uint Starts { get; set; }    // GPREGRET2
        public void Reset() { regs.Clear(); }
        public uint ReadDoubleWord(long at)
        {
            switch(at)
            {
                case 0x400: return Reasons;
                case 0x40C: return fast ? 0x10001u : 0;
                case 0x418: return slow ? 0x10001u : 0;
                case 0x438: return Cable ? 3u : 0;
                case 0x51C: return Keep;
                case 0x520: return Starts;
                default: return regs.TryGetValue(at, out var v) ? v : 0;
            }
        }
        public void WriteDoubleWord(long at, uint value)
        {
            switch(at)
            {
                case 0x000: fast = true; regs[0x100] = 1; break;
                case 0x004: fast = false; break;
                case 0x008: slow = true; regs[0x104] = 1; break;
                case 0x00C: slow = false; break;
                case 0x400: Reasons &= ~value; break;
                case 0x500:
                    this.Log(LogLevel.Info, "MESHABLE off");
                    break;
                case 0x51C:
                    Keep = value & 0xff;
                    if(Keep == 0x57) this.Log(LogLevel.Info, "MESHABLE drive wanted");
                    break;
                case 0x520: Starts = value & 0xff; break;
                default: regs[at] = value; break;
            }
        }
        private bool fast, slow;
        private readonly Dictionary<long, uint> regs = new Dictionary<long, uint>();
    }

    // RTC1 as FreeRTOS uses it: only its beat, which Renode's own has not.
    public class Beat : IDoubleWordPeripheral, IKnownSize
    {
        public Beat(IMachine machine)
        {
            IRQ = new GPIO();
            timer = new LimitTimer(machine.ClockSource, 1024, this, "beat", 1, autoUpdate: true, eventEnabled: true);
            timer.LimitReached += () => { came = true; Show(); };
        }
        public long Size => 0x1000;
        public GPIO IRQ { get; }
        public void Reset() { timer.Reset(); came = wanted = false; Show(); }
        public uint ReadDoubleWord(long at) { return at == 0x100 && came ? 1u : 0; }
        public void WriteDoubleWord(long at, uint value)
        {
            if(at == 0x000) timer.Enabled = true;
            if(at == 0x100) came = value != 0;
            if(at == 0x304) wanted |= (value & 1) != 0;
            Show();
        }
        private void Show() { IRQ.Set(came && wanted); }
        private bool came, wanted;
        private readonly LimitTimer timer;
    }

    // RTC0, Bluetooth's clock. Renode's own tells of a moment late, and a packet that
    // is due then comes before the receiver's timer runs.
    public class Clock : IDoubleWordPeripheral, IKnownSize, INRFEventProvider
    {
        public Clock(IMachine machine)
        {
            this.machine = machine;
            IRQ = new GPIO();
            tick = new LimitTimer(machine.ClockSource, 32768, this, "tick", 1, autoUpdate: true, eventEnabled: true);
            tick.LimitReached += () => { regs[0x100] = 1; Show(); };
        }
        public long Size => 0x1000;
        public GPIO IRQ { get; }
        public event Action<uint> EventTriggered;
        public void Reset() { regs.Clear(); wanted = events = 0; runs = false; turn++; Show(); }
        public uint ReadDoubleWord(long at)
        {
            if(at == 0x304 || at == 0x308) return wanted;
            if(at == 0x504) return (uint)(Ticks & 0xffffff);
            return regs.TryGetValue(at, out var v) ? v : 0;
        }
        public void WriteDoubleWord(long at, uint value)
        {
            if(at == 0x000) { runs = true; began = Now; Plan(); }
            else if(at == 0x004) { runs = false; turn++; }
            else if(at == 0x008) { began = Now; Plan(); }
            else if(at == 0x304) wanted |= value;
            else if(at == 0x308) wanted &= ~value;
            else if(at == 0x344) events |= value;
            else if(at == 0x348) events &= ~value;
            else
            {
                regs[at] = value;
                if(at >= 0x540 && at < 0x550) Plan();
            }
            tick.Enabled = runs && (wanted & 1) != 0;
            Show();
        }
        private double Now => machine.LocalTimeSource.ElapsedVirtualTime.TotalMicroseconds;
        private long Ticks => runs ? (long)((Now - began) * 32768 / 1e6 + 0.001) : 0;
        private void Plan()
        {
            if(!runs) return;
            turn++;
            for(var i = 0; i < 4; i++)
                if(regs.TryGetValue(0x540 + 4 * i, out var cc)) At(cc, 0x140 + 4 * i);
            At(0, 0x104);
        }
        private void At(uint tick, long what)
        {
            var now = Ticks;
            var wait = (tick - now) & 0xffffff;
            Until(began + (now + (wait == 0 ? 0x1000000 : wait)) * 1e6 / 32768 - Now, what);
        }
        private void Until(double microseconds, long what)
        {
            var mine = turn;
            machine.ScheduleAction(TimeInterval.FromMicroseconds((ulong)Math.Max(1, microseconds)), _ =>
            {
                if(mine != turn) return;
                if(((events | wanted) >> (int)((what - 0x100) / 4) & 1) != 0) regs[what] = 1;
                if((events >> (int)((what - 0x100) / 4) & 1) != 0) EventTriggered?.Invoke((uint)what);
                Show();
                Until(512e6, what);
            });
        }
        private void Show()
        {
            var on = false;
            for(var i = 0; i < 20; i++)
                on |= (wanted >> i & 1) != 0 && ReadDoubleWord(0x100 + 4 * i) != 0;
            IRQ.Set(on);
        }
        private uint wanted, events;
        private bool runs;
        private double began;
        private readonly LimitTimer tick;
        private int turn;
        private readonly IMachine machine;
        private readonly Dictionary<long, uint> regs = new Dictionary<long, uint>();
    }

    // TIMER0, the microseconds of a packet. Renode's own does not know the order to
    // shut down, after which it begins at nought.
    public class Micros : IDoubleWordPeripheral, IKnownSize, INRFEventProvider
    {
        public Micros(IMachine machine) { this.machine = machine; }
        public long Size => 0x1000;
        public event Action<uint> EventTriggered;
        public void Reset() { regs.Clear(); runs = false; stood = 0; turn++; }
        public uint ReadDoubleWord(long at) { return regs.TryGetValue(at, out var v) ? v : 0; }
        public void WriteDoubleWord(long at, uint value)
        {
            if(at == 0x000 && !runs) { began = Now - stood; runs = true; }
            else if(at == 0x004 || at == 0x010)
            {
                stood = at == 0x010 ? 0 : Count;
                runs = false;
            }
            else if(at == 0x00C) { stood = 0; began = Now; }
            else if(at >= 0x040 && at < 0x058) regs[0x540 + at - 0x040] = Count;
            else regs[at] = value;
            Plan();
        }
        private long Now => (long)machine.LocalTimeSource.ElapsedVirtualTime.TotalMicroseconds;
        private uint Count => runs ? (uint)(Now - began) : stood;
        private void Plan()
        {
            turn++;
            if(!runs) return;
            var mine = turn;
            for(var i = 0; i < 6; i++)
            {
                if(!regs.TryGetValue(0x540 + 4 * i, out var cc) || cc <= Count) continue;
                var what = 0x140 + 4 * i;
                machine.ScheduleAction(TimeInterval.FromMicroseconds((ulong)(cc - Count)), _ =>
                {
                    if(mine != turn) return;
                    regs[what] = 1;
                    EventTriggered?.Invoke((uint)what);
                });
            }
        }
        private bool runs;
        private long began;
        private uint stood;
        private int turn;
        private readonly IMachine machine;
        private readonly Dictionary<long, uint> regs = new Dictionary<long, uint>();
    }

    // The flash's own orders: pages erased whole or in parts of a few milliseconds.
    public class Nvmc : IDoubleWordPeripheral, IKnownSize
    {
        public Nvmc(IMachine machine) { this.machine = machine; }
        public long Size => 0x1000;
        public uint Erased { get; private set; }
        public void Reset() { config = 0; part = 0; }
        public uint ReadDoubleWord(long at) { return at == 0x400 || at == 0x408 ? 1u : at == 0x504 ? config : 0; }
        public void WriteDoubleWord(long at, uint value)
        {
            if(at == 0x504) config = value;
            else if(at == 0x51C) partMs = value;
            else if((at == 0x508 || at == 0x518) && config == 2)
            {
                if(at == 0x518)
                {
                    part = value == page ? part + partMs : partMs;
                    page = value;
                    if(part < 85) return;
                    part = 0;
                }
                machine.SystemBus.WriteBytes(Enumerable.Repeat((byte)0xff, 4096).ToArray(), value);
                Erased++;
            }
            else if(at == 0x508 || at == 0x518) this.Log(LogLevel.Error, "MESHABLE erase while not allowed");
        }
        private uint config, part, partMs, page;
        private readonly IMachine machine;
    }

    // The cable's own part, as far as starting it goes: nobody is at the other end.
    public class Usb : IDoubleWordPeripheral, IKnownSize
    {
        public long Size => 0x1000;
        public bool Shown => ReadDoubleWord(0x504) == 1;
        public void Reset() { regs.Clear(); }
        public uint ReadDoubleWord(long at) { return regs.TryGetValue(at, out var v) ? v : 0; }
        public void WriteDoubleWord(long at, uint value)
        {
            if(at == 0x400) regs[at] = ReadDoubleWord(at) & ~value;
            else regs[at] = value;
            if(at == 0x500 && value == 1) regs[0x400] = 0x800;
        }
        private readonly Dictionary<long, uint> regs = new Dictionary<long, uint>();
    }

    // Any orders end at once: the converter of the battery's voltage.
    public class Adc : IDoubleWordPeripheral, IKnownSize
    {
        public Adc(IMachine machine) { this.machine = machine; }
        public long Size => 0x1000;
        public uint Millivolts { get; set; } = 3900;
        public void Reset() { regs.Clear(); }
        public uint ReadDoubleWord(long at) { return regs.TryGetValue(at, out var v) ? v : 0; }
        public void WriteDoubleWord(long at, uint value)
        {
            regs[at] = value;
            if(at == 0x000) regs[0x100] = 1;
            if(at == 0x008) regs[0x114] = 1;
            if(at == 0x004)
            {
                machine.SystemBus.WriteWord(ReadDoubleWord(0x62C), (ushort)(Millivolts / 2 * 4096 / 3000));
                regs[0x104] = 1;
            }
        }
        private readonly IMachine machine;
        private readonly Dictionary<long, uint> regs = new Dictionary<long, uint>();
    }

    // The bus with the movement sensor on it, in one: only what TWIM does here.
    public class Motion : IDoubleWordPeripheral, IKnownSize
    {
        public Motion(IMachine machine) { this.machine = machine; }
        public long Size => 0x1000;
        public bool Walks { get; set; }
        public void Reset() { regs.Clear(); }
        public uint ReadDoubleWord(long at) { return regs.TryGetValue(at, out var v) ? v : 0; }
        public void WriteDoubleWord(long at, uint value)
        {
            regs[at] = at == 0x4C4 ? 0 : value;
            if(at != 0x008) return;
            regs[0x104] = 1;
            if(ReadDoubleWord(0x588) != 0x12)
            {
                regs[0x4C4] = 2;
                regs[0x124] = 1;
                return;
            }
            var sent = machine.SystemBus.ReadBytes(ReadDoubleWord(0x544), (int)ReadDoubleWord(0x548));
            var count = (int)ReadDoubleWord(0x538);
            if(count == 0) return;
            var answer = new byte[count];
            if(sent[0] == 0) answer[0] = 0x90;
            else if(sent[0] == 1)
            {
                step = !step;
                var z = (short)((4096 + (Walks && step ? 600 : 0)) * 4);
                answer[4] = (byte)z;
                answer[5] = (byte)(z >> 8);
            }
            machine.SystemBus.WriteBytes(answer, ReadDoubleWord(0x534));
        }
        private bool step;
        private readonly IMachine machine;
        private readonly Dictionary<long, uint> regs = new Dictionary<long, uint>();
    }

    // An LR1110, as Semtech's user manual describes its orders. Line 0: select, 1: reset.
    public class Lr1110 : ISPIPeripheral, IGPIOReceiver
    {
        public Lr1110(IMachine machine) { this.machine = machine; Busy = new GPIO(); Irq = new GPIO(); }
        public GPIO Busy { get; }
        public GPIO Irq { get; }
        public uint Sent { get; private set; }
        public string Last { get; private set; } = "";
        public bool Listens { get; private set; }
        public void Reset() { answer = new byte[0]; irq = 0; order.Clear(); Show(); }
        public void OnGPIO(int line, bool high)
        {
            if(line == 1) { if(!high) Reset(); return; }
            if(high && order.Count > 0) Done();
            order.Clear();
        }
        public byte Transmit(byte data)
        {
            var i = order.Count;
            order.Add(data);
            if(order[0] == 0) return i > 0 && i <= answer.Length ? answer[i - 1] : (byte)0;
            return i >= 2 && i < 6 && order[0] == 1 && order[1] == 0 ? (byte)(irq >> (8 * (5 - i))) : (byte)0;
        }
        public void FinishTransmission() { }
        // A frame out of the air.
        public void Hear(string hex)
        {
            if(!Listens) return;
            frame = Enumerable.Range(0, hex.Length / 2).Select(k => Convert.ToByte(hex.Substring(2 * k, 2), 16)).ToArray();
            irq |= 8;
            Show();
        }
        private void Done()
        {
            if(order[0] == 0) { answer = new byte[0]; return; }
            var op = order[0] << 8 | order[1];
            switch(op)
            {
                case 0x0101: answer = new byte[] { 0x22, 0x01, 0x04, 0x01 }; break;
                case 0x010D: answer = new byte[] { 0, 0 }; break;
                case 0x0109: load = order.Skip(2).ToArray(); break;
                case 0x010A: answer = frame.Skip(order[2]).Take(order[3]).ToArray(); break;
                case 0x0203: answer = new byte[] { (byte)frame.Length, 0 }; break;
                case 0x0204: answer = new byte[] { 120, 20, 120 }; break;
                case 0x0114: irq &= ~(uint)(order[2] << 24 | order[3] << 16 | order[4] << 8 | order[5]); break;
                case 0x011C: Listens = false; break;
                case 0x0209: Listens = true; break;
                case 0x020A:
                    Listens = false;
                    Sent++;
                    Last = string.Concat(load.Select(b => b.ToString("x2")));
                    this.Log(LogLevel.Info, "MESHABLE sent {0}", Last);
                    machine.ScheduleAction(TimeInterval.FromMilliseconds(400), _ => { irq |= 4; Show(); });
                    break;
                default:
                    this.Log(LogLevel.Info, "MESHABLE order {0}", string.Concat(order.Select(b => b.ToString("x2"))));
                    break;
            }
            Show();
        }
        private void Show() { Irq.Set(irq != 0); Busy.Set(false); }
        private uint irq;
        private byte[] answer = new byte[0], load = new byte[0], frame = new byte[0];
        private readonly List<byte> order = new List<byte>();
        private readonly IMachine machine;
    }

    // The Bluetooth radio, with the times of the air: Renode's own is ready at once
    // and hands out frames that came while it did not listen, which NimBLE never meets.
    public class Radio : IDoubleWordPeripheral, IKnownSize, IRadio, INRFEventProvider
    {
        public Radio(IMachine machine) { this.machine = machine; IRQ = new GPIO(); }
        public long Size => 0x1000;
        public GPIO IRQ { get; }
        public int Channel { get { return (int)(ReadDoubleWord(0x508) & 0x7f); } set { } }
        public uint Frames { get; private set; }
        public event Action<IRadio, byte[]> FrameSent;
        public event Action<uint> EventTriggered;
        public void Reset() { regs.Clear(); wanted = 0; state = 0; turn++; Show(); }
        public uint ReadDoubleWord(long at)
        {
            switch(at)
            {
                case 0x304: case 0x308: return wanted;
                case 0x400: return 1;
                case 0x548: return 60;
                case 0x550: return state;
                default: return regs.TryGetValue(at, out var v) ? v : 0;
            }
        }
        public void WriteDoubleWord(long at, uint value)
        {
            switch(at)
            {
                case 0x000: Ramp(9, 10, 0x154); return;
                case 0x004: Ramp(1, 2, 0x158); return;
                case 0x008: Start(); return;
                case 0x00C: state = state == 3 ? 2 : state; turn++; return;
                case 0x010: Disable(); return;
                case 0x304: wanted |= value; break;
                case 0x308: wanted &= ~value; break;
                case 0x560:
                    regs[at] = value;
                    if(receiving && value > counted) Count(value, value - counted);
                    break;
                case 0xFFC: if(value == 0) Reset(); break;
                default: regs[at] = value; break;
            }
            Show();
        }
        public void ReceiveFrame(byte[] frame, IRadio sender)
        {
            if(state != 3) Say("misses", frame.Skip(4).Take(2).ToArray());
            if(state != 3 || receiving || !frame.Take(4).SequenceEqual(Address())) return;
            receiving = true;
            Say("hears", frame.Skip(4).Take(2).ToArray()); this.Log(LogLevel.Noisy, "BYTES {0}", string.Concat(frame.Skip(6).Take(frame[5]).Select(b => b.ToString("x2"))));
            var to = ReadDoubleWord(0x504);
            var length = Math.Min(frame[5], ReadDoubleWord(0x518) & 0xff);
            machine.SystemBus.WriteBytes(frame.Skip(4).Take(2).ToArray(), to);
            machine.SystemBus.WriteBytes(frame.Skip(6).Take((int)length).ToArray(), to + 3);
            counted = 0;
            Event(0x104);
            Event(0x11C);
            if((Shorts & 0x40) != 0) Count(ReadDoubleWord(0x560), ReadDoubleWord(0x560));
            heard = Now + (2 + length + 3) * 8;
            After((2 + length + 3) * 8, () => { receiving = false; state = 2; Event(0x108); Event(0x130); End(); });
        }
        private void Say(string what, byte[] head)
        {
            this.Log(LogLevel.Noisy, "MESHABLE {0} us {1} type {2:x2} length {3} on {4}",
                Now, what, head[0], head[1], Channel);
        }
        private long Now => (long)machine.LocalTimeSource.ElapsedVirtualTime.TotalMicroseconds;
        private long heard;
        private uint Shorts => ReadDoubleWord(0x200);
        private byte[] Address()
        {
            var b = BitConverter.GetBytes(ReadDoubleWord(0x51C));
            return new[] { b[1], b[2], b[3], (byte)ReadDoubleWord(0x524) };
        }
        private void Count(uint value, uint wait) { After(wait, () => { counted = value; Event(0x128); }); }
        private void Ramp(uint during, uint then, long ready)
        {
            turn++;
            receiving = false;
            state = during;
            After(40, () =>
            {
                state = then;
                Event(0x100);
                Event(ready);
                if((Shorts & (1u | (then == 10 ? 1u << 18 : 1u << 19))) != 0) Start();
            });
        }
        private void Start()
        {
            if(state == 2) { state = 3; return; }
            if(state != 10) return;
            state = 11;
            // 40 microseconds in the air. Two chips here are up to two steps of time
            // apart, which an answer, due 150 microseconds later, has no room for.
            After(Now - heard < 400 ? 40 - 2 * Step : 40, () =>
            {
                var from = ReadDoubleWord(0x504);
                var head = machine.SystemBus.ReadBytes(from, 2);
                var frame = Address().Concat(head).Concat(machine.SystemBus.ReadBytes(from + 3, head[1])).ToArray();
                Frames++;
                Say("sends", head);
                Event(0x104);
                FrameSent?.Invoke(this, frame);
                After((uint)(2 + head[1] + 3) * 8, () => { state = 10; Event(0x108); End(); });
            });
        }
        private void End()
        {
            Event(0x10C);
            Event(0x16C);
            if((Shorts & (2u | 1u << 20)) != 0) Disable();
        }
        private void Disable()
        {
            turn++;
            receiving = false;
            state = 0;
            Event(0x110);
            if((Shorts & 4) != 0) Ramp(9, 10, 0x154);
            else if((Shorts & 8) != 0) Ramp(1, 2, 0x158);
        }
        private void After(uint microseconds, Action what)
        {
            var mine = turn;
            // On the emulator's own steps of time: between them timers are read wrong.
            microseconds = (microseconds + Step - 1) / Step * Step;
            machine.ScheduleAction(TimeInterval.FromMicroseconds(microseconds), _ => { if(mine == turn) what(); });
        }
        private void Event(long at)
        {
            // What hangs on it by wire (the timer's note of when) comes before the program.
            regs[at] = 1;
            EventTriggered?.Invoke((uint)at);
            machine.LocalTimeSource.ExecuteInNearestSyncedState(_ => Show());
        }
        private void Show()
        {
            var on = false;
            for(var i = 0; i < 28; i++)
                on |= (wanted >> i & 1) != 0 && ReadDoubleWord(0x100 + 4 * i) != 0;
            IRQ.Set(on);
        }
        public uint Step { get; set; } = 10;
        private uint wanted, state, counted;
        private int turn;
        private bool receiving;
        private readonly IMachine machine;
        private readonly Dictionary<long, uint> regs = new Dictionary<long, uint>();
    }

    // Its encryption, without any: what is checked is that both ends switch to it at
    // the same moment. Four bytes more stand for the sum at the end.
    public class Seal : IDoubleWordPeripheral, IKnownSize
    {
        public Seal(IMachine machine) { this.machine = machine; }
        public long Size => 0x1000;
        public uint Sealed { get; private set; }
        public uint Opened { get; private set; }
        public uint Wrong { get; private set; }
        public void Reset() { regs.Clear(); }
        public uint ReadDoubleWord(long at) { return regs.TryGetValue(at, out var v) ? v : 0; }
        public void WriteDoubleWord(long at, uint value)
        {
            if(at == 0x000 && ReadDoubleWord(0x500) == 2)
            {
                regs[0x100] = 1;
                if((ReadDoubleWord(0x200) & 1) != 0) Crypt();
            }
            else if(at == 0x004 && ReadDoubleWord(0x500) == 2) Crypt();
            else regs[at] = value;
        }
        private void Crypt()
        {
            uint from = ReadDoubleWord(0x50C), to = ReadDoubleWord(0x510);
            var bytes = machine.SystemBus.ReadBytes(from, 3);
            var length = bytes[1];
            var opens = (ReadDoubleWord(0x504) & 1) != 0;
            var body = machine.SystemBus.ReadBytes(from + 3, length);
            if(length > 0 && opens)
            {
                var good = length > 4 && body.Skip(length - 4).SequenceEqual(new byte[] { 0x5e, 0xa1, 0xed, 0x21 });
                regs[0x400] = good ? 1u : 0;
                if(good) Opened++; else Wrong++;
                body = body.Take(Math.Max(0, length - 4)).ToArray();
            }
            else if(length > 0)
            {
                Sealed++;
                body = body.Concat(new byte[] { 0x5e, 0xa1, 0xed, 0x21 }).ToArray();
            }
            bytes[1] = (byte)body.Length;
            machine.SystemBus.WriteBytes(bytes, to);
            if(body.Length > 0) machine.SystemBus.WriteBytes(body, to + 3);
            regs[0x104] = 1;
        }
        private readonly IMachine machine;
        private readonly Dictionary<long, uint> regs = new Dictionary<long, uint>();
    }
}
