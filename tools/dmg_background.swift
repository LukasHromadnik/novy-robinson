// Draws the background of the installer window (an arrow on a light colour): swift dmg_background.swift <out.png> <scale>
import AppKit
let a = CommandLine.arguments, s = CGFloat(Double(a[2])!), w: CGFloat = 600, h: CGFloat = 380
let c = CGContext(data: nil, width: Int(w * s), height: Int(h * s), bitsPerComponent: 8, bytesPerRow: 0,
                  space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)!
c.scaleBy(x: s, y: s)
c.setFillColor(CGColor(srgbRed: 0.96, green: 0.94, blue: 0.89, alpha: 1)); c.fill(CGRect(x: 0, y: 0, width: w, height: h))
c.setStrokeColor(CGColor(srgbRed: 0.80, green: 0.42, blue: 0.10, alpha: 1)); c.setLineWidth(9); c.setLineCap(.round); c.setLineJoin(.round)
let y = h - 170 // the icons are 170 pt from the top
c.move(to: CGPoint(x: 257, y: y)); c.addLine(to: CGPoint(x: 343, y: y))
c.move(to: CGPoint(x: 317, y: y + 26)); c.addLine(to: CGPoint(x: 343, y: y)); c.addLine(to: CGPoint(x: 317, y: y - 26)); c.strokePath()
try! NSBitmapImageRep(cgImage: c.makeImage()!).representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: a[1]))
