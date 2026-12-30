// loopback.cs — запис того, що йде на колонки (порівняння PCSX2 --sound з hm_headless --wav). loopback.exe секунд файл.f32
// Збірка й запуск (з WSL, у теці на диску Windows): /mnt/c/Windows/Microsoft.NET/Framework/v4.0.30319/csc.exe /platform:x86 ФАЙЛ.cs
using System; using System.IO; using System.Runtime.InteropServices; using System.Threading; using System.Diagnostics;
static class P {
  [DllImport("ole32.dll")] static extern int CoInitializeEx(IntPtr r, uint f);
  [DllImport("ole32.dll")] static extern int CoCreateInstance(ref Guid c, IntPtr o, uint ctx, ref Guid i, out IntPtr p);
  static T V<T>(IntPtr o, int idx) where T : class { IntPtr vt = Marshal.ReadIntPtr(o); return (T)(object)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(vt, idx * IntPtr.Size), typeof(T)); }
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int GetDef(IntPtr t, int flow, int role, out IntPtr dev);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int Activate(IntPtr t, ref Guid iid, int ctx, IntPtr p, out IntPtr o);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int MixFmt(IntPtr t, out IntPtr wf);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int Init(IntPtr t, int mode, int flags, long dur, long per, IntPtr wf, IntPtr g);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int Svc(IntPtr t, ref Guid iid, out IntPtr o);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int Go(IntPtr t);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int Next(IntPtr t, out int n);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int GetBuf(IntPtr t, out IntPtr d, out int n, out int fl, IntPtr a, IntPtr b);
  [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int RelBuf(IntPtr t, int n);
  [MTAThread] static int Main(string[] a) {
    CoInitializeEx(IntPtr.Zero, 0); Guid c = new Guid("BCDE0395-E52F-467C-8E3D-C4579291692E"), i = new Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), ac = new Guid("1CB9AD4C-DBFA-4c32-B178-C2F568A703B2"), cc = new Guid("C8ADBD64-E71E-48a0-A4DE-185C395CD317");
    IntPtr en, dev, cl, wf, cap; CoCreateInstance(ref c, IntPtr.Zero, 23, ref i, out en); int hr = V<GetDef>(en, 4)(en, 0, 0, out dev); if (hr != 0) { Console.WriteLine("no device {0:x8}", hr); return 1; }
    V<Activate>(dev, 3)(dev, ref ac, 23, IntPtr.Zero, out cl); V<MixFmt>(cl, 8)(cl, out wf); int ch = Marshal.ReadInt16(wf, 2), rate = Marshal.ReadInt32(wf, 4), bits = Marshal.ReadInt16(wf, 14);
    hr = V<Init>(cl, 3)(cl, 0, 0x20000, 10000000, 0, wf, IntPtr.Zero); Console.WriteLine("init {0:x8} rate={1} ch={2} bits={3}", hr, rate, ch, bits); V<Svc>(cl, 14)(cl, ref cc, out cap); V<Go>(cl, 10)(cl);
    Stopwatch w = Stopwatch.StartNew(); double sec = double.Parse(a[0], System.Globalization.CultureInfo.InvariantCulture); long tot = 0;
    using (BinaryWriter o = new BinaryWriter(File.Create(a[1]))) while (w.Elapsed.TotalSeconds < sec) { int n; V<Next>(cap, 5)(cap, out n); while (n > 0) { IntPtr d; int k, fl; V<GetBuf>(cap, 3)(cap, out d, out k, out fl, IntPtr.Zero, IntPtr.Zero);
        float[] x = new float[k * ch]; if ((fl & 2) == 0) Marshal.Copy(d, x, 0, x.Length); for (int q = 0; q < k; q++) { o.Write(x[q * ch]); o.Write(ch > 1 ? x[q * ch + 1] : x[q * ch]); } tot += k; V<RelBuf>(cap, 4)(cap, k); V<Next>(cap, 5)(cap, out n); } Thread.Sleep(5); }
    V<Go>(cl, 11)(cl); Console.WriteLine("frames {0}", tot); return 0; } }
