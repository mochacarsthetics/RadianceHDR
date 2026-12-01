using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

namespace RadianceHDR.UI.Interop
{
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct RhdrParams
    {
        public float PeakBrightness;
        public float PaperWhite;
        public float HighlightRolloff;
        public float Contrast;
        public float Saturation;
        public float GamutExpansion;
        public float BlackFloor;
        public float HuePreservation;
        public float SdrDecodeGamma;
        public float Deband;
        public float SplitScreen;
        public float SplitPosition;
        public int CalibMode;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8, CharSet = CharSet.Unicode)]
    public struct RhdrDisplayInfo
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
        public string DeviceName;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)]
        public string FriendlyName;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string PnpId;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
        public string MatchedPresetId;

        public int Left;
        public int Top;
        public int Width;
        public int Height;
        public int HdrSupported;
        public int HdrActive;
        public float MinLuminance;
        public float MaxLuminance;
        public float MaxFullFrameLuminance;
        public float SdrWhiteLevelNits;
        public int BitsPerColor;

        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 2)]
        public float[] RedPrimary;

        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 2)]
        public float[] GreenPrimary;

        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 2)]
        public float[] BluePrimary;

        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 2)]
        public float[] WhitePoint;

        public int IsPrimary;

        public string DisplayLabel =>
            string.IsNullOrWhiteSpace(PnpId)
                ? $"{FriendlyName} ({Width}x{Height})"
                : $"{FriendlyName} [{PnpId}] ({Width}x{Height})";
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8, CharSet = CharSet.Unicode)]
    public struct RhdrWindowEntry
    {
        public ulong Hwnd;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)]
        public string Title;

        public int Width;
        public int Height;

        public string DisplayLabel => $"{Title} ({Width}x{Height})";
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8, CharSet = CharSet.Unicode)]
    public struct RhdrEngineStatus
    {
        public int Active;
        public int CalibMode;
        public ulong TargetHwnd;
        public float Fps;
        public int ShaderOk;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 512)]
        public string LastError;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)]
        public string TargetTitle;
    }

    public static class CoreInterop
    {
        private const string DllName = "RadianceHDRCore.dll";

        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern IntPtr rhdr_create(string shaderPath);

        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern void rhdr_destroy(IntPtr handle);

        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        private static extern int rhdr_get_displays([Out] RhdrDisplayInfo[] outList, int maxCount);

        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        private static extern int rhdr_list_windows([Out] RhdrWindowEntry[] outList, int maxCount);

        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int rhdr_get_foreground_window(out RhdrWindowEntry outWin);

        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern void rhdr_set_params(IntPtr handle, ref RhdrParams parameters);

        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern void rhdr_set_ui_hwnd(IntPtr handle, ulong uiHwnd);

        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int rhdr_start_window(IntPtr handle, ulong targetHwnd);

        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int rhdr_start_calibration(IntPtr handle, int displayIndex, int calibMode);

        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern void rhdr_stop(IntPtr handle);

        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int rhdr_reload_shader(
            IntPtr handle,
            string shaderPath,
            [Out] char[] errBuf,
            int errBufChars);

        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern void rhdr_get_status(IntPtr handle, out RhdrEngineStatus outStatus);

        public static List<RhdrDisplayInfo> GetDisplays()
        {
            var arr = new RhdrDisplayInfo[16];
            int count = rhdr_get_displays(arr, arr.Length);
            var list = new List<RhdrDisplayInfo>();
            for (int i = 0; i < count && i < arr.Length; i++)
                list.Add(arr[i]);
            return list;
        }

        public static List<RhdrWindowEntry> ListWindows()
        {
            var arr = new RhdrWindowEntry[128];
            int count = rhdr_list_windows(arr, arr.Length);
            var list = new List<RhdrWindowEntry>();
            for (int i = 0; i < count && i < arr.Length; i++)
                list.Add(arr[i]);
            return list;
        }

        public static (bool ok, string error) ReloadShader(IntPtr handle, string shaderPath)
        {
            var buf = new char[1024];
            int res = rhdr_reload_shader(handle, shaderPath, buf, buf.Length);
            string msg = new string(buf).TrimEnd('\0', '\r', '\n', ' ');
            return (res != 0, msg);
        }

        // Win32 helpers for DWM theme chrome and global hotkeys
        public const int DWMWA_USE_IMMERSIVE_DARK_MODE = 20;
        public const int DWMWA_WINDOW_CORNER_PREFERENCE = 33;
        public const int DWMWCP_ROUND = 2;

        public const int WM_HOTKEY = 0x0312;
        public const uint MOD_ALT = 0x0001;
        public const uint MOD_SHIFT = 0x0004;
        public const uint MOD_NOREPEAT = 0x4000;

        [DllImport("dwmapi.dll")]
        public static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int attrValue, int attrSize);

        [StructLayout(LayoutKind.Sequential)]
        public struct RECT { public int Left, Top, Right, Bottom; }

        [DllImport("user32.dll")]
        [return: MarshalAs(UnmanagedType.Bool)]
        public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);

        [DllImport("user32.dll")]
        [return: MarshalAs(UnmanagedType.Bool)]
        public static extern bool RegisterHotKey(IntPtr hWnd, int id, uint fsModifiers, uint vk);

        [DllImport("user32.dll")]
        [return: MarshalAs(UnmanagedType.Bool)]
        public static extern bool UnregisterHotKey(IntPtr hWnd, int id);
    }
}
