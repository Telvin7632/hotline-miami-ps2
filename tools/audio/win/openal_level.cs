// openal_level.cs — рівень OpenAL тими самими викликами, що й HotlineGL.exe (0x428120, 0x428260): моно й стерео, AL_GAIN = гучність / 100.
// Писати вихід — loopback.exe. Збірка — як у loopback.cs (x86: OpenAL32.dll — 32-бітна). Тон 1 кГц, −26 дБ; між тонами пауза 0.4 с.
using System; using System.Runtime.InteropServices; using System.Threading;
static class P {
  const string L = "OpenAL32.dll"; const CallingConvention C = CallingConvention.Cdecl;
  [DllImport(L, CallingConvention = C)] static extern IntPtr alcOpenDevice(IntPtr n);
  [DllImport(L, CallingConvention = C)] static extern IntPtr alcGetString(IntPtr d, int e);
  [DllImport(L, CallingConvention = C)] static extern IntPtr alcCreateContext(IntPtr d, IntPtr a);
  [DllImport(L, CallingConvention = C)] static extern byte alcMakeContextCurrent(IntPtr c);
  [DllImport(L, CallingConvention = C)] static extern IntPtr alGetString(int e);
  [DllImport(L, CallingConvention = C)] static extern void alGenBuffers(int n, out uint b);
  [DllImport(L, CallingConvention = C)] static extern void alBufferData(uint b, int f, short[] d, int s, int r);
  [DllImport(L, CallingConvention = C)] static extern void alGenSources(int n, out uint s);
  [DllImport(L, CallingConvention = C)] static extern void alSourcei(uint s, int p, int v);
  [DllImport(L, CallingConvention = C)] static extern void alSourcef(uint s, int p, float v);
  [DllImport(L, CallingConvention = C)] static extern void alSourcePlay(uint s);
  [DllImport(L, CallingConvention = C)] static extern int alGetError();
  static void Tone(int ch, float gain, double hz) {
    short[] d = new short[22050 * ch]; for (int i = 0; i < 22050; i++) for (int c = 0; c < ch; c++) d[i * ch + c] = (short)Math.Round(1642.3 * Math.Sin(2 * Math.PI * hz * i / 44100));
    uint b, s; alGenBuffers(1, out b); alBufferData(b, ch == 2 ? 0x1103 : 0x1101, d, d.Length * 2, 44100); alGenSources(1, out s);
    alSourcei(s, 0x1009, (int)b); alSourcei(s, 0x1007, 0); alSourcef(s, 0x100a, gain); alSourcePlay(s); Console.WriteLine("ch={0} gain={1} hz={2} err={3:x}", ch, gain, hz, alGetError()); Thread.Sleep(900); }
  static int Main() {
    IntPtr dev = alcOpenDevice(IntPtr.Zero); if (dev == IntPtr.Zero) { Console.WriteLine("no device"); return 1; }
    alcMakeContextCurrent(alcCreateContext(dev, IntPtr.Zero));
    Console.WriteLine("{0} | {1} | {2}", Marshal.PtrToStringAnsi(alcGetString(dev, 0x1005)), Marshal.PtrToStringAnsi(alGetString(0xB002)), Marshal.PtrToStringAnsi(alGetString(0xB003)));
    Thread.Sleep(500); Tone(1, 1f, 1000); Tone(2, 1f, 1000); Tone(1, 0.5f, 1000); Tone(1, 0.79f, 1000); Tone(2, 0.5f, 1000); Tone(1, 1f, 12000); return 0; } }
