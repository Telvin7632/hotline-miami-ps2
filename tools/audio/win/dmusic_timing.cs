// dmusic_timing.cs — коли DirectMusic каже «грає» (IsPlaying) після PlaySegmentEx / StopEx і чи приймає буфер ефекти (docs/GM7_RUNNER.md, розділ 12).
// Збірка й запуск (з WSL, у теці на диску Windows): /mnt/c/Windows/Microsoft.NET/Framework/v4.0.30319/csc.exe /platform:x86 ФАЙЛ.cs
// Поруч мають лежати sndGlass1.wav, sndHit.wav, sndThrow.wav з build/extracted/sounds. Звуку не чути: гучність шляху −96 дБ.
// Вимір поведінки DirectMusic тими самими викликами, що раннер GM 7.0 (InitAudio(8, 64, 0x3f, NULL), CreateStandardAudioPath(8, 64, TRUE),
// PlaySegmentEx(flags = 0x80), IsPlaying, SetFX на буфері шляху).
using System; using System.IO; using System.Diagnostics; using System.Runtime.InteropServices; using System.Threading;
static class P {
  [DllImport("ole32.dll")] static extern int CoInitializeEx(IntPtr r, uint f);
  [DllImport("ole32.dll")] static extern int CoCreateInstance(ref Guid c, IntPtr o, uint ctx, ref Guid i, out IntPtr p);
  [DllImport("kernel32.dll")] static extern IntPtr GetConsoleWindow();
  [DllImport("user32.dll")] static extern IntPtr GetDesktopWindow();
  static T V<T>(IntPtr o, int off) where T : class { IntPtr vt = Marshal.ReadIntPtr(o); return (T)(object)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(vt, off), typeof(T)); }
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int InitAudio(IntPtr t, IntPtr a, IntPtr b, IntPtr hwnd, int type, int ch, int flags, IntPtr prm);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int CreatePath(IntPtr t, int type, int ch, int act, out IntPtr path);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int GetObj(IntPtr t, IntPtr desc, ref Guid iid, out IntPtr o);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int SegParam(IntPtr t, ref Guid g, int grp, int idx, int time, IntPtr p);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int Download(IntPtr t, IntPtr perf);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int SetRep(IntPtr t, int n);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int PlayEx(IntPtr t, IntPtr src, IntPtr nm, IntPtr tr, int fl, long st, out IntPtr state, IntPtr from, IntPtr path);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int IsPl(IntPtr t, IntPtr seg, IntPtr st);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int StopEx(IntPtr t, IntPtr o, long time, int fl);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int SetVol(IntPtr t, int v, int dur);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int GetInPath(IntPtr t, int pch, int stage, int buf, ref Guid g, int idx, ref Guid iid, out IntPtr o);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int GetFmt(IntPtr t, IntPtr fmt, int n, out int w);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int GetStat(IntPtr t, out int st);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int SetFX(IntPtr t, int n, IntPtr desc, IntPtr res);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int GetCaps(IntPtr t, IntPtr caps);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int CloseDown(IntPtr t);
  static Guid G(string s) { return new Guid(s); }
  static IntPtr perf, loader;
  static IntPtr Load(string f) {
    byte[] d = File.ReadAllBytes(f); IntPtr m = Marshal.AllocHGlobal(d.Length); Marshal.Copy(d, 0, m, d.Length);
    IntPtr desc = Marshal.AllocHGlobal(0x350); for (int i = 0; i < 0x350; i += 4) Marshal.WriteInt32(desc, i, 0);
    Marshal.WriteInt32(desc, 0, 0x350); Marshal.WriteInt32(desc, 4, 0x402);
    Marshal.Copy(G("d2ac2882-b39b-11d1-8704-00600893b1bd").ToByteArray(), 0, new IntPtr(desc.ToInt32() + 0x18), 16);
    Marshal.WriteInt64(desc, 0x340, d.Length); Marshal.WriteInt32(desc, 0x348, m.ToInt32());
    Guid iid = G("c6784488-41a3-418f-aa15-b35093ba42d4"); IntPtr seg;
    int hr = V<GetObj>(loader, 0xc)(loader, desc, ref iid, out seg); Console.WriteLine("GetObject {0} hr={1:x8}", Path.GetFileName(f), hr);
    Guid midi = G("06621075-e92e-11d1-a8c5-00c04fa3726e"); V<SegParam>(seg, 0x4c)(seg, ref midi, -1, 0, 0, IntPtr.Zero);
    hr = V<Download>(seg, 0x74)(seg, perf); if (hr != 0) Console.WriteLine("Download hr={0:x8}", hr);
    return seg;
  }
  static IntPtr PathNew(int vol) { IntPtr p; int hr = V<CreatePath>(perf, 0xc4)(perf, 8, 0x40, -1, out p); if (hr != 0) Console.WriteLine("CreatePath hr={0:x8}", hr);
    V<SetVol>(p, 0x14)(p, vol, 0); return p; }
  static IntPtr Buf(IntPtr path) { Guid z = Guid.Empty, iid = G("6825a449-7524-4d82-920f-50e36ab3ab1e"), all = G("aa114de5-c262-4169-a1c8-23d698cc73b5"); IntPtr b;
    int hr = V<GetInPath>(path, 0xc)(path, unchecked((int)0xfffffffb), 0x6000, 0, ref all, 0, ref iid, out b); Console.WriteLine("GetObjectInPath buffer hr={0:x8}", hr); return hr < 0 ? IntPtr.Zero : b; }
  static int Play(IntPtr seg, IntPtr path, int rep) { IntPtr st; V<SetRep>(seg, 0x18)(seg, rep); return V<PlayEx>(perf, 0xb4)(perf, seg, IntPtr.Zero, IntPtr.Zero, 0x80, 0, out st, IntPtr.Zero, path); }
  static bool Playing(IntPtr seg) { return V<IsPl>(perf, 0x38)(perf, seg, IntPtr.Zero) == 0; }
  static void Fx(string nm, IntPtr path, string fx) {
    IntPtr b = Buf(path); if (b == IntPtr.Zero) return;
    int stt; V<GetStat>(b, 0x24)(b, out stt); IntPtr caps = Marshal.AllocHGlobal(20); Marshal.WriteInt32(caps, 0, 20); V<GetCaps>(b, 0xc)(b, caps);
    IntPtr wf = Marshal.AllocHGlobal(64); int w; V<GetFmt>(b, 0x14)(b, wf, 64, out w);
    Console.WriteLine("{0}: buffer status={1:x} caps={2:x8} rate={3} ch={4} bits={5}", nm, stt, Marshal.ReadInt32(caps, 4), Marshal.ReadInt32(wf, 4), Marshal.ReadInt16(wf, 2), Marshal.ReadInt16(wf, 14));
    IntPtr d = Marshal.AllocHGlobal(0x20), r = Marshal.AllocHGlobal(4); for (int i = 0; i < 0x20; i += 4) Marshal.WriteInt32(d, i, 0); Marshal.WriteInt32(d, 0, 0x20);
    Marshal.Copy(G(fx).ToByteArray(), 0, new IntPtr(d.ToInt32() + 8), 16); Marshal.WriteInt32(r, 0, -1);
    int hr = V<SetFX>(b, 0x54)(b, 1, d, r); Console.WriteLine("{0}: SetFX hr={1:x8} result={2}", nm, hr, Marshal.ReadInt32(r));
  }
  [STAThread] static void Main(string[] a) {
    CoInitializeEx(IntPtr.Zero, 2);
    Guid cp = G("d2ac2881-b39b-11d1-8704-00600893b1bd"), ip = G("679c4137-c62e-4147-b2b4-9d569acb254c"), cl = G("d2ac2892-b39b-11d1-8704-00600893b1bd"), il = G("19e7c08c-0a44-4e6a-a116-595a7cd5de8c");
    Console.WriteLine("perf {0:x8}", CoCreateInstance(ref cp, IntPtr.Zero, 3, ref ip, out perf)); Console.WriteLine("loader {0:x8}", CoCreateInstance(ref cl, IntPtr.Zero, 3, ref il, out loader));
    IntPtr h = GetConsoleWindow(); if (h == IntPtr.Zero) h = GetDesktopWindow();
    Console.WriteLine("InitAudio {0:x8}", V<InitAudio>(perf, 0xb0)(perf, IntPtr.Zero, IntPtr.Zero, h, 8, 0x40, 0x3f, IntPtr.Zero));
    Thread.Sleep(200);
    string dir = AppDomain.CurrentDomain.BaseDirectory;
    string[] n = { "sndGlass1.wav", "sndHit.wav", "sndThrow.wav" };
    foreach (string f in n) {
      IntPtr s = Load(dir + f), p = PathNew(-9600);
      for (int k = 0; k < 4; k++) {
        Stopwatch w = Stopwatch.StartNew(); int hr = Play(s, p, 0); double call = w.Elapsed.TotalMilliseconds; bool same = Playing(s); double on = -1, off = -1; 
        while (w.Elapsed.TotalMilliseconds < 4000) { bool q = Playing(s); double t = w.Elapsed.TotalMilliseconds; if (q && on < 0) on = t; if (!q && on >= 0) { off = t; break; } Thread.Sleep(1); }
        Console.WriteLine("{0}: hr={1:x8} call_ms={2:f1} same_step={3} on_ms={4:f1} off_ms={5:f1} heard_ms={6:f1}", f, hr, call, same, on, off, off - on); Thread.Sleep(37 * k);
      }
      // два запуски поспіль: чи грають разом (тривалість від другого)
      { Stopwatch w = Stopwatch.StartNew(); Play(s, p, 0); Thread.Sleep(60); double t2 = w.Elapsed.TotalMilliseconds; Play(s, p, 0); double off = -1; Thread.Sleep(150);
        while (w.Elapsed.TotalMilliseconds < 4000) { if (!Playing(s)) { off = w.Elapsed.TotalMilliseconds; break; } Thread.Sleep(1); } Console.WriteLine("{0}: second play at {1:f1}, off {2:f1}", f, t2, off); }
      // StopEx
      { Stopwatch w = Stopwatch.StartNew(); Play(s, p, -1); Thread.Sleep(400); bool b0 = Playing(s); w = Stopwatch.StartNew(); V<StopEx>(perf, 0xb8)(perf, s, 0, 0); bool b1 = Playing(s); double off = -1;
        while (w.Elapsed.TotalMilliseconds < 2000) { if (!Playing(s)) { off = w.Elapsed.TotalMilliseconds; break; } Thread.Sleep(1); } Console.WriteLine("{0}: loop playing={1}; after StopEx same_step={2} off_ms={3:f1}", f, b0, b1, off); }
    }
    Fx("sndGlass2 chorus", PathNew(-9600), "efe6629c-81f7-4281-bd91-c9d604a95af6");
    Fx("sndCarEngine flanger", PathNew(-9600), "efca3d92-dfd8-4672-a603-7420894bad98");
    V<CloseDown>(perf, 0x98)(perf);
  }
}
