import CoreGraphics

/// Turns pointer movement into a dial level. Pushing up or right gives more, down or left gives less.
/// Going round the dial works as well: once the path is clearly a circle, the dial lines up with the
/// whole turn so far and follows the angle from then on.
struct Turn {
    /// Points of travel from silent to full.
    static let travel: CGFloat = 150
    /// The dial's own sweep, three quarters of a circle.
    static let sweep: CGFloat = 1.5 * .pi

    private(set) var level: CGFloat
    private(set) var isRound = false
    private let start: CGFloat
    private var last: CGPoint, distance: CGFloat = 0
    private var around: CGFloat = 0                     // radians travelled clockwise
    private var nearest: CGFloat, farthest: CGFloat     // from the centre

    /// `point` is relative to the dial's centre, with y pointing up.
    init(at point: CGPoint, level: CGFloat) {
        self.level = level
        start = level
        last = point
        nearest = hypot(point.x, point.y)
        farthest = nearest
    }

    /// Too small to be anything but a click.
    var isClick: Bool { distance < 3 }

    /// `hand` is how far the hand itself moved. Pass it when the edge of the screen is holding the pointer
    /// back, so the dial can still be turned all the way. Otherwise the pointer alone is the truth.
    mutating func move(to point: CGPoint, hand: CGVector? = nil, fine: Bool = false) {
        let push = hand ?? CGVector(dx: point.x - last.x, dy: point.y - last.y)
        let scale: CGFloat = fine ? 0.25 : 1
        var clockwise = atan2(last.y, last.x) - atan2(point.y, point.x)
        if clockwise > .pi { clockwise -= 2 * .pi } else if clockwise < -.pi { clockwise += 2 * .pi }
        last = point
        distance += hypot(push.dx, push.dy)
        around += clockwise
        nearest = min(nearest, hypot(point.x, point.y))
        farthest = max(farthest, hypot(point.x, point.y))

        if isRound {
            level += clockwise / Self.sweep * scale
        } else if nearest > 9, abs(around) > 0.9, farthest / nearest < 1.45 {
            // A straight push past the dial changes its distance long before it gets this far round.
            isRound = true
            level = start + around / Self.sweep * scale
        } else {
            level += (push.dy + push.dx) / Self.travel * scale
        }
        level = min(1, max(0, level))
    }
}
