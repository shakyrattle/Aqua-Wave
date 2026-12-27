// Draws the Home Menu banner (meta/banner.png, 256 x 128, see-through round the logo) for the .cia version.
// Mac only: the build uses the finished picture.
//
//     swift tools/make_banner.swift assets/fonts/CherryBombOne-Regular.ttf meta/banner.png
import AppKit
import CoreText

let w = 256, h = 128, big = 4
let fontURL = URL(fileURLWithPath: CommandLine.arguments[1]) as CFURL
CTFontManagerRegisterFontsForURL(fontURL, .process, nil)
let descriptor = (CTFontManagerCreateFontDescriptorsFromURL(fontURL) as! [CTFontDescriptor])[0]
let space = CGColorSpace(name: CGColorSpace.sRGB)!
func canvas(_ w: Int, _ h: Int) -> CGContext {
    CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: 0, space: space,
              bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
}
func rgb(_ v: Int, _ a: CGFloat = 1) -> CGColor {
    CGColor(srgbRed: CGFloat(v >> 16 & 255) / 255, green: CGFloat(v >> 8 & 255) / 255, blue: CGFloat(v & 255) / 255, alpha: a)
}
let c = canvas(w * big, h * big)
c.scaleBy(x: CGFloat(big), y: CGFloat(big)) // y goes up
func disc(_ x: CGFloat, _ y: CGFloat, _ r: CGFloat, _ color: CGColor) {
    c.setFillColor(color)
    c.fillEllipse(in: CGRect(x: x - r, y: y - r, width: r * 2, height: r * 2))
}
func shade(_ top: Int, _ bottom: Int, _ from: CGFloat, _ to: CGFloat) {
    let g = CGGradient(colorsSpace: space, colors: [rgb(top), rgb(bottom)] as CFArray, locations: [0, 1])!
    c.drawLinearGradient(g, start: CGPoint(x: 0, y: from), end: CGPoint(x: 0, y: to), options: [])
}

// The round logo, half full of water, with a note.
let cx: CGFloat = 128, cy: CGFloat = 80, r: CGFloat = 40
disc(cx, cy - 2, r + 1, rgb(0x0B4F7A, 0.45))
disc(cx, cy, r, rgb(0xFFFFFF))
c.saveGState()
c.addEllipse(in: CGRect(x: cx - r + 3, y: cy - r + 3, width: (r - 3) * 2, height: (r - 3) * 2))
c.clip()
shade(0x7FDDF7, 0x2BA3DC, cy + r, cy - r)
for (base, phase, color) in [(cy - 6, 0.0, rgb(0x1787C4, 0.75)), (cy - 13, 1.9, rgb(0x0B66A3, 0.85))] as [(CGFloat, Double, CGColor)] {
    c.beginPath()
    c.move(to: CGPoint(x: cx - r, y: cy - r))
    for i in 0...80 {
        c.addLine(to: CGPoint(x: cx - r + CGFloat(i), y: base + 3.5 * CGFloat(sin(Double(i) / 9 + phase))))
    }
    c.addLine(to: CGPoint(x: cx + r, y: cy - r))
    c.setFillColor(color)
    c.fillPath()
}
c.setFillColor(rgb(0xFFFFFF, 0.38))
c.fillEllipse(in: CGRect(x: cx - 27, y: cy + 8, width: 54, height: 27))
c.restoreGState()
func note(_ dx: CGFloat, _ dy: CGFloat, _ color: CGColor) {
    c.setFillColor(color)
    c.setStrokeColor(color)
    c.saveGState()
    c.translateBy(x: cx - 6 + dx, y: cy - 12 + dy)
    c.rotate(by: 0.35)
    c.fillEllipse(in: CGRect(x: -9, y: -6.5, width: 18, height: 13))
    c.restoreGState()
    c.fill(CGRect(x: cx - 1.5 + dx, y: cy - 11 + dy, width: 4.5, height: 33))
    c.setLineWidth(5.5)
    c.setLineCap(.round)
    c.move(to: CGPoint(x: cx + 1 + dx, y: cy + 20 + dy))
    c.addQuadCurve(to: CGPoint(x: cx + 14 + dx, y: cy + 6 + dy), control: CGPoint(x: cx + 13 + dx, y: cy + 15 + dy))
    c.strokePath()
}
note(0, -1.5, rgb(0x0B4F7A, 0.5))
note(0, 0, rgb(0xFFFFFF))

// Bubbles.
for (x, y, s) in [(70, 92, 8), (54, 70, 5), (78, 62, 4), (187, 98, 6), (201, 76, 9), (182, 60, 4)] as [(CGFloat, CGFloat, CGFloat)] {
    disc(x, y, s, rgb(0xFFFFFF, 0.9))
    disc(x, y, s - 1.2, rgb(0x5CC8EE))
    disc(x - s * 0.3, y + s * 0.34, s * 0.28, rgb(0xFFFFFF))
}

// The name, with a white edge so it reads on any Home Menu theme.
let font = CTFontCreateWithFontDescriptor(descriptor, 38, nil)
let line = CTLineCreateWithAttributedString(NSAttributedString(string: "Aqua Wave", attributes: [.font: font]))
let bounds = CTLineGetBoundsWithOptions(line, .useGlyphPathBounds)
let path = CGMutablePath()
for run in CTLineGetGlyphRuns(line) as! [CTRun] {
    for i in 0..<CTRunGetGlyphCount(run) {
        var glyph = CGGlyph(), at = CGPoint()
        CTRunGetGlyphs(run, CFRange(location: i, length: 1), &glyph)
        CTRunGetPositions(run, CFRange(location: i, length: 1), &at)
        if let p = CTFontCreatePathForGlyph(font, glyph, nil) {
            path.addPath(p, transform: CGAffineTransform(translationX: at.x, y: at.y))
        }
    }
}
c.translateBy(x: cx - bounds.midX, y: 6 - bounds.minY)
c.setLineJoin(.round)
c.addPath(path)
c.setStrokeColor(rgb(0x0B4F7A))
c.setLineWidth(8)
c.strokePath()
c.addPath(path)
c.setStrokeColor(rgb(0xFFFFFF))
c.setLineWidth(5)
c.strokePath()
c.addPath(path)
c.clip()
shade(0x4CC3EE, 0x0F77B8, bounds.maxY, bounds.minY)

let small = canvas(w, h)
small.interpolationQuality = .high
small.draw(c.makeImage()!, in: CGRect(x: 0, y: 0, width: w, height: h))
let png = NSBitmapImageRep(cgImage: small.makeImage()!).representation(using: .png, properties: [:])!
try! png.write(to: URL(fileURLWithPath: CommandLine.arguments[2]))
