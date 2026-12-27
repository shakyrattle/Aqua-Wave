// Draws the app's icon (icon.png, 48 x 48) in the style of the Home Menu banner (make_banner.swift): the round logo half
// full of water, with a note and bubbles. Mac only: the build uses the finished picture. When the icon changes, raise
// CIA_VERSION in the Makefile, or the Home Menu keeps showing the old one.
//
//     swift tools/make_icon.swift icon.png
import AppKit

let size = 48, big = 8
let space = CGColorSpace(name: CGColorSpace.sRGB)!
func canvas(_ side: Int) -> CGContext {
    CGContext(data: nil, width: side, height: side, bitsPerComponent: 8, bytesPerRow: 0, space: space,
              bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
}
func rgb(_ v: Int, _ a: CGFloat = 1) -> CGColor {
    CGColor(srgbRed: CGFloat(v >> 16 & 255) / 255, green: CGFloat(v >> 8 & 255) / 255, blue: CGFloat(v & 255) / 255, alpha: a)
}
let c = canvas(size * big)
c.scaleBy(x: CGFloat(big) / 2, y: CGFloat(big) / 2) // drawn on 96 x 96, y goes up
func disc(_ x: CGFloat, _ y: CGFloat, _ r: CGFloat, _ color: CGColor) {
    c.setFillColor(color)
    c.fillEllipse(in: CGRect(x: x - r, y: y - r, width: r * 2, height: r * 2))
}
func shade(_ top: Int, _ bottom: Int, _ from: CGFloat, _ to: CGFloat) {
    let g = CGGradient(colorsSpace: space, colors: [rgb(top), rgb(bottom)] as CFArray, locations: [0, 1])!
    c.drawLinearGradient(g, start: CGPoint(x: 0, y: from), end: CGPoint(x: 0, y: to), options: [])
}

// Pale water behind, so the logo's white ring stands out, with bubbles in the corners.
shade(0xA6E8FA, 0x3FB2E3, 96, 0)
for (x, y, s) in [(11, 83, 6.5), (87, 11, 7), (86, 84, 4.5), (9, 12, 4.5)] as [(CGFloat, CGFloat, CGFloat)] {
    disc(x, y, s, rgb(0xFFFFFF, 0.9))
    disc(x, y, s - 1.6, rgb(0x5CC8EE))
    disc(x - s * 0.3, y + s * 0.34, s * 0.3, rgb(0xFFFFFF))
}

// The logo, as on the banner; the ring and the note a little bolder, as it is seen small.
let cx: CGFloat = 48, cy: CGFloat = 49, r: CGFloat = 43
disc(cx, cy - 2.5, r + 0.5, rgb(0x0B4F7A, 0.5))
disc(cx, cy, r, rgb(0xFFFFFF))
c.saveGState()
c.addEllipse(in: CGRect(x: cx - r + 4, y: cy - r + 4, width: (r - 4) * 2, height: (r - 4) * 2))
c.clip()
shade(0x7FDDF7, 0x2BA3DC, cy + r, cy - r)
for (base, phase, color) in [(cy - 6, 0.0, rgb(0x1787C4, 0.8)), (cy - 14, 1.9, rgb(0x0B66A3, 0.9))] as [(CGFloat, Double, CGColor)] {
    c.beginPath()
    c.move(to: CGPoint(x: cx - r, y: cy - r))
    for i in 0...86 {
        c.addLine(to: CGPoint(x: cx - r + CGFloat(i), y: base + 4 * CGFloat(sin(Double(i) / 9 + phase))))
    }
    c.addLine(to: CGPoint(x: cx + r, y: cy - r))
    c.setFillColor(color)
    c.fillPath()
}
c.setFillColor(rgb(0xFFFFFF, 0.38))
c.fillEllipse(in: CGRect(x: cx - 29, y: cy + 8, width: 58, height: 29))
c.restoreGState()
func note(_ dy: CGFloat, _ color: CGColor) {
    c.saveGState()
    c.translateBy(x: cx - 1, y: cy - 1 + dy)
    c.scaleBy(x: 1.12, y: 1.12)
    c.setFillColor(color)
    c.setStrokeColor(color)
    c.saveGState()
    c.translateBy(x: -6, y: -12)
    c.rotate(by: 0.35)
    c.fillEllipse(in: CGRect(x: -9.5, y: -7, width: 19, height: 14))
    c.restoreGState()
    c.fill(CGRect(x: -2, y: -11, width: 5.4, height: 33))
    c.setLineWidth(6.4)
    c.setLineCap(.round)
    c.move(to: CGPoint(x: 1, y: 19.5))
    c.addQuadCurve(to: CGPoint(x: 14, y: 6), control: CGPoint(x: 13, y: 15))
    c.strokePath()
    c.restoreGState()
}
note(-2, rgb(0x0B4F7A, 0.55))
note(0, rgb(0xFFFFFF))

let small = canvas(size)
small.interpolationQuality = .high
small.draw(c.makeImage()!, in: CGRect(x: 0, y: 0, width: size, height: size))
let png = NSBitmapImageRep(cgImage: small.makeImage()!).representation(using: .png, properties: [:])!
try! png.write(to: URL(fileURLWithPath: CommandLine.arguments[1]))
