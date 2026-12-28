// NFNT (Macintosh bitmap font, FontRec) decoder for ClueFinders 4th Grade font.rsc.
// Fields are little-endian here (converted for the PC build). Layout (Inside Macintosh: Text):
//   i16 fontType, firstChar, lastChar, widMax, kernMax, nDescent, fRectWidth, fRectHeight,
//       owTLoc, ascent, descent, leading, rowWords
//   u16 bitImage[rowWords * fRectHeight]        (1 bpp strike, MSB = leftmost pixel)
//   u16 locTable[lastChar - firstChar + 3]      (bit offset of each glyph in the strike)
//   u16 owTable [lastChar - firstChar + 3]      (byte 0 = offset (add kernMax), byte 1 = advance; FFFF = missing)
//                                               stored in Mac byte order even though the header is little-endian
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Text;

namespace Cf4 {

public class NfntGlyph { public int Code, StrikeX, ImageWidth, Offset, Advance; public bool Missing; }

public class Nfnt {
    public int FontType, FirstChar, LastChar, WidMax, KernMax, NDescent, FRectWidth, FRectHeight, OwTLoc, Ascent, Descent, Leading, RowWords;
    public bool SwapStrikeBytes;      // true if the 1-bpp strike's words were byte-swapped by the PC conversion
    public byte[] Strike;             // rowWords*2 bytes per row, MSB-first
    public List<NfntGlyph> Glyphs = new List<NfntGlyph>();
    public NfntGlyph MissingGlyph;    // glyph used for absent characters (index last+1)

    static short S(byte[] b, int o) { return (short)(b[o] | b[o + 1] << 8); }

    public static Nfnt Load(byte[] b, bool swapStrike) {
        var f = new Nfnt { SwapStrikeBytes = swapStrike };
        int[] h = new int[13];
        for (int i = 0; i < 13; i++) h[i] = S(b, i * 2);
        f.FontType = h[0] & 0xFFFF; f.FirstChar = h[1]; f.LastChar = h[2]; f.WidMax = h[3]; f.KernMax = h[4];
        f.NDescent = h[5]; f.FRectWidth = h[6]; f.FRectHeight = h[7]; f.OwTLoc = h[8] & 0xFFFF;
        f.Ascent = h[9]; f.Descent = h[10]; f.Leading = h[11]; f.RowWords = h[12];
        int strikeLen = f.RowWords * 2 * f.FRectHeight;
        f.Strike = new byte[strikeLen];
        Array.Copy(b, 26, f.Strike, 0, strikeLen);
        if (swapStrike) for (int i = 0; i + 1 < strikeLen; i += 2) { byte t = f.Strike[i]; f.Strike[i] = f.Strike[i + 1]; f.Strike[i + 1] = t; }
        int n = f.LastChar - f.FirstChar + 3;
        int loc = 26 + strikeLen, ow = loc + n * 2;
        // owTLoc is the word offset from its own field (offset 16) to the owTable; cross-check
        int owFromHeader = 16 + f.OwTLoc * 2;
        if (owFromHeader != ow && owFromHeader + n * 2 <= b.Length) ow = owFromHeader;
        for (int i = 0; i < n - 1; i++) {
            int x0 = S(b, loc + i * 2) & 0xFFFF, x1 = S(b, loc + (i + 1) * 2) & 0xFFFF;
            // owTable entries were NOT byte-swapped by the PC conversion: byte 0 = offset, byte 1 = advance
            int w = b[ow + i * 2] << 8 | b[ow + i * 2 + 1];
            var g = new NfntGlyph { Code = f.FirstChar + i, StrikeX = x0, ImageWidth = x1 - x0 };
            if (w == 0xFFFF) g.Missing = true; else { g.Offset = (w >> 8) + f.KernMax; g.Advance = w & 0xFF; }
            if (i == n - 2) f.MissingGlyph = g; else f.Glyphs.Add(g);
        }
        return f;
    }

    public bool Pixel(int x, int y) {
        int byteIdx = y * RowWords * 2 + (x >> 3);
        return byteIdx < Strike.Length && (Strike[byteIdx] & (0x80 >> (x & 7))) != 0;
    }

    public NfntGlyph Get(int c) {
        if (c < FirstChar || c > LastChar) return MissingGlyph;
        var g = Glyphs[c - FirstChar];
        return g.Missing ? MissingGlyph : g;
    }

    // Draws text at (x, baselineY); returns advance.
    public int DrawText(Bitmap bmp, string s, int x, int baseline, Color col) {
        int pen = x;
        foreach (char ch in s) {
            var g = Get(ch & 0xFF); if (g == null) continue;
            for (int yy = 0; yy < FRectHeight; yy++)
                for (int xx = 0; xx < g.ImageWidth; xx++)
                    if (Pixel(g.StrikeX + xx, yy)) {
                        int px = pen + g.Offset + xx, py = baseline - Ascent + yy;
                        if (px >= 0 && py >= 0 && px < bmp.Width && py < bmp.Height) bmp.SetPixel(px, py, col);
                    }
            pen += g.Advance;
        }
        return pen - x;
    }

    public int Measure(string s) { int w = 0; foreach (char ch in s) { var g = Get(ch & 0xFF); if (g != null) w += g.Advance; } return w; }

    public string Describe() {
        return string.Format("fontType=0x{0:X4} chars {1}-{2} widMax={3} kernMax={4} nDescent={5} fRect={6}x{7} ascent={8} descent={9} leading={10} rowWords={11} strikeWidth={12}px glyphs={13}",
            FontType, FirstChar, LastChar, WidMax, KernMax, NDescent, FRectWidth, FRectHeight, Ascent, Descent, Leading, RowWords, RowWords * 16,
            Glyphs.FindAll(g => !g.Missing).Count);
    }
}

public static class NfntExport {
    // Specimen: pangram lines + a 16x16 code-chart of every glyph
    public static void Specimen(Nfnt f, string title, string path) {
        int lineH = f.Ascent + f.Descent + f.Leading + 2;
        string[] lines = {
            title,
            "The quick brown fox jumps over the lazy dog.",
            "THE QUICK BROWN FOX JUMPS OVER THE LAZY DOG",
            "0123456789  !\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~",
            "ClueFinders: Joni, Santiago, Owen, Leslie & LapTrap",
        };
        int cell = Math.Max(f.FRectWidth, lineH) + 6;
        int textW = 0; foreach (var l in lines) textW = Math.Max(textW, f.Measure(l));
        int W = Math.Max(textW + 24, 16 * cell + 40), H = 12 + lines.Length * lineH + 16 + 16 * cell + 12;
        using (var bmp = new Bitmap(W, H, PixelFormat.Format32bppArgb)) {
            using (var g = Graphics.FromImage(bmp)) g.Clear(Color.White);
            int y = 12 + f.Ascent;
            foreach (var l in lines) { f.DrawText(bmp, l, 12, y, Color.Black); y += lineH; }
            int top = y - f.Ascent + 16;
            using (var gr = Graphics.FromImage(bmp)) {
                var pen = new Pen(Color.FromArgb(220, 220, 220));
                for (int i = 0; i <= 16; i++) { gr.DrawLine(pen, 30, top + i * cell, 30 + 16 * cell, top + i * cell); gr.DrawLine(pen, 30 + i * cell, top, 30 + i * cell, top + 16 * cell); }
            }
            for (int c = 0; c < 256; c++) {
                if (c < f.FirstChar || c > f.LastChar || f.Glyphs[c - f.FirstChar].Missing) continue;
                int cx = 30 + (c % 16) * cell + 3, cy = top + (c / 16) * cell + 3 + f.Ascent;
                f.DrawText(bmp, ((char)c).ToString(), cx, cy, Color.Black);
            }
            bmp.Save(path, ImageFormat.Png);
        }
    }

    // Atlas (one glyph per cell, 16x16 grid, white on transparent) + metrics JSON for reuse
    public static void Atlas(Nfnt f, string pngPath, string jsonPath) {
        int cw = Math.Max(1, f.FRectWidth), ch = f.FRectHeight;
        using (var bmp = new Bitmap(16 * cw, 16 * ch, PixelFormat.Format32bppArgb)) {
            var sb = new StringBuilder();
            sb.AppendFormat("{{\"ascent\":{0},\"descent\":{1},\"leading\":{2},\"kernMax\":{3},\"cellW\":{4},\"cellH\":{5},\"glyphs\":{{", f.Ascent, f.Descent, f.Leading, f.KernMax, cw, ch);
            bool first = true;
            foreach (var g in f.Glyphs) {
                if (g.Missing || g.Code > 255) continue;
                int ox = (g.Code % 16) * cw, oy = (g.Code / 16) * ch;
                for (int y = 0; y < ch; y++) for (int x = 0; x < g.ImageWidth && x < cw; x++)
                    if (f.Pixel(g.StrikeX + x, y)) bmp.SetPixel(ox + x, oy + y, Color.White);
                if (!first) sb.Append(','); first = false;
                sb.AppendFormat("\"{0}\":{{\"x\":{1},\"y\":{2},\"w\":{3},\"offset\":{4},\"advance\":{5}}}", g.Code, ox, oy, g.ImageWidth, g.Offset, g.Advance);
            }
            sb.Append("}}");
            bmp.Save(pngPath, ImageFormat.Png);
            File.WriteAllText(jsonPath, sb.ToString());
        }
    }
}
}
