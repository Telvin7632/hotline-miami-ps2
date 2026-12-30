// dmusic_capture.cs — справжній вихід синтезатора DirectMusic: файл.wav гучність_мБ … → файл_гучність.raw (s16 стерео 22050). Запис — власним DMO в
// ланцюжку ефектів буфера (у пристрій іде тиша). Режим «dmo chorus|flanger вхід.raw вихід.raw канали» — ефект Windows без пристрою. Розділ 12.
// Збірка й запуск (з WSL, у теці на диску Windows): /mnt/c/Windows/Microsoft.NET/Framework/v4.0.30319/csc.exe /platform:x86 ФАЙЛ.cs
// Вимір поведінки DirectMusic тими самими викликами, що раннер GM 7.0 (InitAudio(8, 64, 0x3f, NULL), CreateStandardAudioPath(8, 64, TRUE),
// PlaySegmentEx(flags = 0x80), IsPlaying, SetFX на буфері шляху).
using System; using System.IO; using System.Diagnostics; using System.Runtime.InteropServices; using System.Threading;

[ComVisible(true), Guid("d8ad0f58-5494-4102-97c5-ec798e59bcf4"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IMO {
  [PreserveSig] int GetStreamCount(out int i, out int o); [PreserveSig] int GetInputStreamInfo(int i, out int f); [PreserveSig] int GetOutputStreamInfo(int i, out int f);
  [PreserveSig] int GetInputType(int i, int t, IntPtr mt); [PreserveSig] int GetOutputType(int i, int t, IntPtr mt); [PreserveSig] int SetInputType(int i, IntPtr mt, int fl); [PreserveSig] int SetOutputType(int i, IntPtr mt, int fl);
  [PreserveSig] int GetInputCurrentType(int i, IntPtr mt); [PreserveSig] int GetOutputCurrentType(int i, IntPtr mt); [PreserveSig] int GetInputSizeInfo(int i, IntPtr a, IntPtr b, IntPtr c); [PreserveSig] int GetOutputSizeInfo(int i, IntPtr a, IntPtr b);
  [PreserveSig] int GetInputMaxLatency(int i, IntPtr l); [PreserveSig] int SetInputMaxLatency(int i, long l); [PreserveSig] int Flush(); [PreserveSig] int Discontinuity(int i); [PreserveSig] int AllocateStreamingResources(); [PreserveSig] int FreeStreamingResources();
  [PreserveSig] int GetInputStatus(int i, out int f); [PreserveSig] int ProcessInput(int i, IntPtr b, int f, long t, long l); [PreserveSig] int ProcessOutput(int f, int n, IntPtr b, out int s); [PreserveSig] int Lock(int l);
}
[ComVisible(true), Guid("651b9ad0-0fc7-4aa9-9538-d89931010741"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IMOIP { [PreserveSig] int Process(int n, IntPtr d, long t, int f); [PreserveSig] int Clone(out IntPtr o); [PreserveSig] int GetLatency(out long l); }
[ComVisible(true), ClassInterface(ClassInterfaceType.None), Guid("5a7c1d52-3f0e-4b5e-9d2a-7b1c8e4f6a01")]
public class Tap : IMO, IMOIP {
  public static MemoryStream ms = new MemoryStream(); public static object L = new object(); public static int rate, ch, calls;
  public int GetStreamCount(out int i, out int o) { i = 1; o = 1; return 0; } public int GetInputStreamInfo(int i, out int f) { f = 7 ; return 0; } public int GetOutputStreamInfo(int i, out int f) { f = 7; return 0; }
  public int GetInputType(int i, int t, IntPtr mt) { return unchecked((int)0x80040206); } public int GetOutputType(int i, int t, IntPtr mt) { return unchecked((int)0x80040206); }
  public int SetInputType(int i, IntPtr mt, int fl) { if (mt != IntPtr.Zero) { IntPtr wf = Marshal.ReadIntPtr(mt, 68); if (wf != IntPtr.Zero) { ch = Marshal.ReadInt16(wf, 2); rate = Marshal.ReadInt32(wf, 4); } } return 0; } public int SetOutputType(int i, IntPtr mt, int fl) { return 0; }
  public int GetInputCurrentType(int i, IntPtr mt) { return unchecked((int)0x80040203); } public int GetOutputCurrentType(int i, IntPtr mt) { return unchecked((int)0x80040203); }
  public int GetInputSizeInfo(int i, IntPtr a, IntPtr b, IntPtr c) { Marshal.WriteInt32(a, 4); if (b != IntPtr.Zero) Marshal.WriteInt32(b, 0); if (c != IntPtr.Zero) Marshal.WriteInt32(c, 1); return 0; } public int GetOutputSizeInfo(int i, IntPtr a, IntPtr b) { Marshal.WriteInt32(a, 4); if (b != IntPtr.Zero) Marshal.WriteInt32(b, 1); return 0; }
  public int GetInputMaxLatency(int i, IntPtr l) { return unchecked((int)0x80004001); } public int SetInputMaxLatency(int i, long l) { return unchecked((int)0x80004001); } public int Flush() { return 0; } public int Discontinuity(int i) { return 0; } public int AllocateStreamingResources() { return 0; } public int FreeStreamingResources() { return 0; }
  public int GetInputStatus(int i, out int f) { f = 1; return 0; } public int ProcessInput(int i, IntPtr b, int f, long t, long l) { return unchecked((int)0x80004001); } public int ProcessOutput(int f, int n, IntPtr b, out int s) { s = 0; return unchecked((int)0x80004001); } public int Lock(int l) { return 0; }
  public int Process(int n, IntPtr d, long t, int f) { byte[] x = new byte[n]; Marshal.Copy(d, x, 0, n); lock (L) { calls++; ms.Write(x, 0, n); } Marshal.Copy(new byte[n], 0, d, n); return 0; }
  public int Clone(out IntPtr o) { o = IntPtr.Zero; return unchecked((int)0x80004001); } public int GetLatency(out long l) { l = 0; return 0; }
}
static class P {
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int LockD(IntPtr t, int off, int n, out IntPtr p1, out int n1, out IntPtr p2, out int n2, int fl);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int UnlockD(IntPtr t, IntPtr p1, int n1, IntPtr p2, int n2);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int PosD(IntPtr t, out int play, out int write);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int BVol(IntPtr t, int v);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int ProcD(IntPtr t, int n, IntPtr data, long tm, int fl);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int QID(IntPtr t, ref Guid g, out IntPtr o);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int SetTypeD(IntPtr t, int idx, IntPtr mt, int fl);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int GetLatD(IntPtr t, out long l);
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
  static void Capture(string f, int vol, string outf) {
    IntPtr s = Load(f), p = PathNew(vol), b = Buf(p); IntPtr d = Marshal.AllocHGlobal(0x20), r = Marshal.AllocHGlobal(4); for (int i = 0; i < 0x20; i += 4) Marshal.WriteInt32(d, i, 0); Marshal.WriteInt32(d, 0, 0x20);
    Marshal.Copy(G("5a7c1d52-3f0e-4b5e-9d2a-7b1c8e4f6a01").ToByteArray(), 0, new IntPtr(d.ToInt32() + 8), 16); Marshal.WriteInt32(r, 0, -1);
    int hv = V<BVol>(b, 0x3c)(b, -10000), hr = V<SetFX>(b, 0x54)(b, 1, d, r); if (hr < 0) { Console.WriteLine("SetFX tap {0:x8} res={1}", hr, Marshal.ReadInt32(r)); return; }
    Thread.Sleep(300); lock (Tap.L) Tap.ms.SetLength(0);
    Stopwatch w = Stopwatch.StartNew(); Play(s, p, 0); bool seen = false; double endt = 1e9;
    while (w.Elapsed.TotalMilliseconds < 12000 && w.Elapsed.TotalMilliseconds < endt) { bool q = Playing(s); if (q) seen = true; if (seen && !q && endt > 1e8) endt = w.Elapsed.TotalMilliseconds + 200; Thread.Sleep(4); }
    byte[] o; lock (Tap.L) o = Tap.ms.ToArray(); V<SetFX>(b, 0x54)(b, 0, IntPtr.Zero, IntPtr.Zero);
    File.WriteAllBytes(outf, o); Console.WriteLine("capture {0} vol={1} bufvol_hr={2:x8} setfx={3:x8} rate={4} ch={5} bytes={6}", Path.GetFileName(f), vol, hv, hr, Tap.rate, Tap.ch, o.Length);
  }
  static void Dmo(string nm, string clsid, string inf, string outf, int ch) {   // DMO ефекту без пристрою: IMediaObjectInPlace::Process, 22050 Гц, 16 біт
    Guid c = G(clsid), imo = G("d8ad0f58-5494-4102-97c5-ec798e59bcf4"), iip = G("651b9ad0-0fc7-4aa9-9538-d89931010741"); IntPtr o, ip;
    int hr = CoCreateInstance(ref c, IntPtr.Zero, 1, ref imo, out o); if (hr < 0) { Console.WriteLine("dmo {0} {1:x8}", nm, hr); return; }
    IntPtr wf = Marshal.AllocHGlobal(18); Marshal.WriteInt16(wf, 0, 1); Marshal.WriteInt16(wf, 2, (short)ch); Marshal.WriteInt32(wf, 4, 22050); Marshal.WriteInt32(wf, 8, 22050 * 2 * ch); Marshal.WriteInt16(wf, 12, (short)(2 * ch)); Marshal.WriteInt16(wf, 14, 16); Marshal.WriteInt16(wf, 16, 0);
    IntPtr mt = Marshal.AllocHGlobal(72); for (int i = 0; i < 72; i += 4) Marshal.WriteInt32(mt, i, 0);
    Marshal.Copy(G("73647561-0000-0010-8000-00aa00389b71").ToByteArray(), 0, mt, 16); Marshal.Copy(G("00000001-0000-0010-8000-00aa00389b71").ToByteArray(), 0, new IntPtr(mt.ToInt32() + 16), 16);
    Marshal.WriteInt32(mt, 32, 1); Marshal.WriteInt32(mt, 40, 2 * ch); Marshal.Copy(G("05589f81-c356-11ce-bf01-00aa0055595a").ToByteArray(), 0, new IntPtr(mt.ToInt32() + 44), 16); Marshal.WriteInt32(mt, 64, 18); Marshal.WriteInt32(mt, 68, wf.ToInt32());
    int h1 = V<SetTypeD>(o, 0x20)(o, 0, mt, 0), h2 = V<SetTypeD>(o, 0x24)(o, 0, mt, 0); int h3 = V<QID>(o, 0)(o, ref iip, out ip);
    byte[] d = File.ReadAllBytes(inf); IntPtr m = Marshal.AllocHGlobal(d.Length); Marshal.Copy(d, 0, m, d.Length); int h4 = 0; int blk = 882 * 2 * ch; for (int i = 0; i + blk <= d.Length && h4 >= 0; i += blk) h4 = V<ProcD>(ip, 0xc)(ip, blk, new IntPtr(m.ToInt32() + i), 0, 0);
    Marshal.Copy(m, d, 0, d.Length); File.WriteAllBytes(outf, d); Console.WriteLine("dmo {0} in={1:x8} out={2:x8} qi={3:x8} proc={4:x8} bytes={5}", nm, h1, h2, h3, h4, d.Length);
  }
  [MTAThread] static void Main(string[] a) {
    CoInitializeEx(IntPtr.Zero, 0); new RegistrationServices().RegisterTypeForComClients(typeof(Tap), RegistrationClassContext.InProcessServer, RegistrationConnectionType.MultipleUse); string dir = AppDomain.CurrentDomain.BaseDirectory;
    if (a.Length == 5 && a[0] == "dmo") { Dmo(a[1], a[1] == "chorus" ? "efe6629c-81f7-4281-bd91-c9d604a95af6" : "efca3d92-dfd8-4672-a603-7420894bad98", dir + a[2], dir + a[3], int.Parse(a[4])); return; }
    Guid cp = G("d2ac2881-b39b-11d1-8704-00600893b1bd"), ip = G("679c4137-c62e-4147-b2b4-9d569acb254c"), cl = G("d2ac2892-b39b-11d1-8704-00600893b1bd"), il = G("19e7c08c-0a44-4e6a-a116-595a7cd5de8c");
    CoCreateInstance(ref cp, IntPtr.Zero, 3, ref ip, out perf); CoCreateInstance(ref cl, IntPtr.Zero, 3, ref il, out loader); IntPtr h = GetConsoleWindow(); if (h == IntPtr.Zero) h = GetDesktopWindow();
    Console.WriteLine("InitAudio {0:x8}", V<InitAudio>(perf, 0xb0)(perf, IntPtr.Zero, IntPtr.Zero, h, 8, 0x40, 0x3f, IntPtr.Zero)); Thread.Sleep(200);
    for (int i = 0; i + 1 < a.Length; i += 2) Capture(dir + a[i], int.Parse(a[i + 1]), dir + Path.GetFileNameWithoutExtension(a[i]) + "_" + a[i + 1] + ".raw");
    V<CloseDown>(perf, 0x98)(perf);
  }
}
