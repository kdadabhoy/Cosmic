// test_sftelem_drivetrain.cpp
//
// The SF_Telem drivetrain calculator's chassis-attitude math, tested directly.
// DrivetrainModel.h is header-only and engine-free (std headers only), so it
// lifts straight into a test TU the same way Telemetry.h does in
// test_sftelem_protocol.cpp.
//
// What is covered: the level / tilt verdict, the tilt angle, the height change
// at a station ahead of the front axle, and the lift planner's keep-pulleys
// mode (exact speed sync on the current pulleys, tilt reported instead of
// required to be zero).
//
// The reference case is the real robot's wheel change. Every expected number
// below is worked by hand in the comment above its check.
//   Old wheels: front 63.5 mm (2.5 in),    rear 88.9 mm (3.5 in)    -> level
//   New wheels: front 67.5 mm (2.6575 in), rear 94.5 mm (3.7205 in) -> rear rides 0.8 mm high
//   Pulleys 20 / 28 tooth at the wheels, 30 tooth at both motors; mount offset 0.5 in (12.7 mm)
//   Wheelbase 287.5 mm; weapon shaft 38.65 mm and fork tip 250 mm ahead of the front axle

#include <doctest.h>

#include "../Projects/SF_Telem/src/DrivetrainModel.h"

#include <cmath>

using namespace Workspace;

namespace
{
    const double k_MmPerIn = 25.4;

    // The robot before the wheel change: the template defaults (2.5 / 3.5 in
    // wheels, 20 / 28 / 30 tooth pulleys, 0.5 in mount offset). Sits level.
    DrivetrainConfig OldWheels()
    {
        return DrivetrainConfig{};
    }

    // The robot after the wheel change, with exact metric diameters.
    DrivetrainConfig NewWheels()
    {
        DrivetrainConfig cfg;
        cfg.frontWheelInches = 67.5 / k_MmPerIn;
        cfg.rearWheelInches  = 94.5 / k_MmPerIn;
        return cfg;
    }
}

// =============================================================================
// Defaults — the numbers the screen starts with
// =============================================================================

TEST_CASE("Drivetrain tilt geometry defaults come from the CAD")
{
    const DrivetrainConfig cfg;

    // 287.5 mm / 25.4 = 11.319 in
    CHECK(cfg.wheelbaseIn * k_MmPerIn         == doctest::Approx(287.5));
    CHECK(cfg.wheelbaseIn                     == doctest::Approx(11.319).epsilon(1e-4));
    CHECK(cfg.stations[0].aheadIn * k_MmPerIn == doctest::Approx(38.65));
    CHECK(cfg.stations[1].aheadIn * k_MmPerIn == doctest::Approx(250.0));

    // Off by default, so a tilt reads NOT LEVEL exactly as it always has.
    CHECK_FALSE(cfg.allowTilt);
    CHECK(cfg.tiltTolIn * k_MmPerIn == doctest::Approx(1.0));
}

// =============================================================================
// Level / tilt verdict and the tilt angle
// =============================================================================

TEST_CASE("The stock 2.5 / 3.5 in wheels on a 0.5 in mount offset sit level")
{
    // rear radius - front radius = 1.75 - 1.25 = 0.5 in = the mount offset
    const ChassisAttitude att = ComputeChassisAttitude(OldWheels());

    CHECK(att.levelOffsetIn == doctest::Approx(0.5));
    CHECK(att.rearHighIn    == doctest::Approx(0.0));
    CHECK(att.tiltDeg       == doctest::Approx(0.0));
    CHECK(att.status        == CHASSIS_LEVEL);
}

TEST_CASE("The 67.5 / 94.5 mm wheels ride 0.8 mm rear-high, 0.16 deg nose down")
{
    // rear radius - front radius = 47.25 - 33.75 = 13.5 mm
    // rear high = 13.5 - 12.7 (mount offset) = 0.8 mm
    // tilt = atan(0.8 / 287.5) = 0.002783 rad = 0.1594 deg, nose down (+)
    const ChassisAttitude att = ComputeChassisAttitude(NewWheels());

    CHECK(att.levelOffsetIn * k_MmPerIn == doctest::Approx(13.5));
    CHECK(att.rearHighIn * k_MmPerIn    == doctest::Approx(0.8));
    CHECK(att.tiltDeg                   == doctest::Approx(0.1594).epsilon(1e-3));

    // 0.8 mm is past the 0.02 in (0.508 mm) level threshold, and tilt is not allowed yet.
    CHECK(att.status == CHASSIS_NOT_LEVEL);
}

TEST_CASE("The wheel sizes as typed into the screen (4 decimals of an inch) give the same tilt")
{
    // (3.7205 - 2.6575) / 2 - 0.5 = 0.0315 in = 0.8001 mm
    DrivetrainConfig cfg;
    cfg.frontWheelInches = 2.6575;
    cfg.rearWheelInches  = 3.7205;
    const ChassisAttitude att = ComputeChassisAttitude(cfg);

    CHECK(att.rearHighIn == doctest::Approx(0.0315));
    CHECK(att.tiltDeg    == doctest::Approx(0.16).epsilon(0.01));
}

TEST_CASE("Allowing tilt turns a mismatch inside the tolerance into TILT OK")
{
    DrivetrainConfig cfg = NewWheels();   // 0.8 mm rear high
    cfg.allowTilt = true;

    // 1.0 mm tolerance: 0.8 <= 1.0 -> accepted
    cfg.tiltTolIn = 1.0 / k_MmPerIn;
    CHECK(ComputeChassisAttitude(cfg).status == CHASSIS_TILT_OK);

    // 0.6 mm tolerance: 0.8 > 0.6 -> still not level
    cfg.tiltTolIn = 0.6 / k_MmPerIn;
    CHECK(ComputeChassisAttitude(cfg).status == CHASSIS_NOT_LEVEL);

    // Exactly on the tolerance counts as inside it.
    cfg.tiltTolIn = 0.8 / k_MmPerIn;
    CHECK(ComputeChassisAttitude(cfg).status == CHASSIS_TILT_OK);

    // The tolerance does nothing while the toggle is off.
    cfg.tiltTolIn = 1.0 / k_MmPerIn;
    cfg.allowTilt = false;
    CHECK(ComputeChassisAttitude(cfg).status == CHASSIS_NOT_LEVEL);
}

TEST_CASE("A level chassis reads LEVEL whether or not tilt is allowed")
{
    DrivetrainConfig cfg = OldWheels();
    cfg.allowTilt = true;
    CHECK(ComputeChassisAttitude(cfg).status == CHASSIS_LEVEL);
}

TEST_CASE("A front end that rides high is a negative, nose-up tilt")
{
    // Shrink the rear wheel by 2 mm of diameter: rear radius drops 1 mm.
    // rear high = (43.45 - 31.75) - 12.7 = -1.0 mm
    // tilt = atan(-1.0 / 287.5) = -0.1993 deg
    DrivetrainConfig cfg = OldWheels();
    cfg.rearWheelInches = 86.9 / k_MmPerIn;
    const ChassisAttitude att = ComputeChassisAttitude(cfg);

    CHECK(att.rearHighIn * k_MmPerIn == doctest::Approx(-1.0));
    CHECK(att.tiltDeg                == doctest::Approx(-0.1993).epsilon(1e-3));
    CHECK(att.status                 == CHASSIS_NOT_LEVEL);
}

TEST_CASE("A longer wheelbase turns the same mismatch into a smaller angle")
{
    // 0.8 mm over 575 mm (twice the wheelbase) = atan(0.8 / 575) = 0.0797 deg
    DrivetrainConfig cfg = NewWheels();
    cfg.wheelbaseIn = 575.0 / k_MmPerIn;
    CHECK(ComputeChassisAttitude(cfg).tiltDeg == doctest::Approx(0.0797).epsilon(1e-3));
}

// =============================================================================
// Height change at a station ahead of the front axle
//   change = frontRise - (rearRise - frontRise) * ahead / wheelbase
// =============================================================================

TEST_CASE("Station height changes for the wheel change match the hand calculation")
{
    const DrivetrainConfig base = OldWheels();
    const DrivetrainConfig cfg  = NewWheels();

    // front rise = (67.5 - 63.5) / 2 = 2.0 mm,  rear rise = (94.5 - 88.9) / 2 = 2.8 mm
    // At the front axle (0 ahead) the change is the front rise itself.
    CHECK(StationHeightChangeIn(cfg, base, 0.0) * k_MmPerIn == doctest::Approx(2.0));

    // At the rear axle (one wheelbase behind) it is the rear rise.
    //   2.0 - 0.8 * (-287.5) / 287.5 = 2.8 mm
    CHECK(StationHeightChangeIn(cfg, base, -cfg.wheelbaseIn) * k_MmPerIn == doctest::Approx(2.8));

    // Weapon shaft, 38.65 mm ahead:  2.0 - 0.8 * 38.65 / 287.5 = 2.0 - 0.1075 = +1.89 mm
    const double shaftMm = StationHeightChangeIn(cfg, base, cfg.stations[0].aheadIn) * k_MmPerIn;
    CHECK(shaftMm == doctest::Approx(1.8925).epsilon(1e-4));
    CHECK(std::round(shaftMm * 100.0) / 100.0 == doctest::Approx(1.89));

    // Fork tip, 250 mm ahead:  2.0 - 0.8 * 250 / 287.5 = 2.0 - 0.6957 = +1.30 mm
    const double forkMm = StationHeightChangeIn(cfg, base, cfg.stations[1].aheadIn) * k_MmPerIn;
    CHECK(forkMm == doctest::Approx(1.3043).epsilon(1e-4));
    CHECK(std::round(forkMm * 100.0) / 100.0 == doctest::Approx(1.30));
}

TEST_CASE("A level lift raises every station by the same amount")
{
    // Both wheels +4 mm of diameter and nothing else: both axles rise 2 mm, no
    // tilt change, so a point 250 mm ahead rises 2 mm too.
    const DrivetrainConfig base = OldWheels();
    DrivetrainConfig cfg = base;
    cfg.frontWheelInches += 4.0 / k_MmPerIn;
    cfg.rearWheelInches  += 4.0 / k_MmPerIn;

    CHECK(StationHeightChangeIn(cfg, base, 250.0 / k_MmPerIn) * k_MmPerIn == doctest::Approx(2.0));
    CHECK(ComputeChassisAttitude(cfg).status == CHASSIS_LEVEL);
}

TEST_CASE("Far enough ahead, a nose-down tilt takes back the whole front rise")
{
    // 2.0 - 0.8 * d / 287.5 = 0  ->  d = 2.0 * 287.5 / 0.8 = 718.75 mm
    const double changeMm = StationHeightChangeIn(NewWheels(), OldWheels(), 718.75 / k_MmPerIn) * k_MmPerIn;
    CHECK(changeMm == doctest::Approx(0.0).epsilon(1e-9));
}

// =============================================================================
// Lift planner, keep-pulleys mode
// =============================================================================

TEST_CASE("Exact sync on 20 / 28 tooth wheel pulleys pins the rear wheel at 7/5 of the front")
{
    // Rfront = 20/30, Rrear = 28/30 -> rear dia = front dia * (28/30) / (20/30) = front * 1.4
    const DrivetrainConfig cfg = OldWheels();
    CHECK(SyncRearDiameterIn(cfg, 2.5)             == doctest::Approx(3.5));
    CHECK(SyncRearDiameterIn(cfg, 67.5 / k_MmPerIn) * k_MmPerIn == doctest::Approx(94.5));
}

TEST_CASE("A 2 mm front lift on the stock pulleys lands on the real 67.5 / 94.5 mm wheels")
{
    // front dia = 63.5 + 2 * 2.0 = 67.5 mm, rear dia = 67.5 * 1.4 = 94.5 mm
    const DrivetrainConfig lifted = LiftKeepingPulleys(OldWheels(), 2.0 / k_MmPerIn);

    CHECK(lifted.frontWheelInches * k_MmPerIn == doctest::Approx(67.5));
    CHECK(lifted.rearWheelInches  * k_MmPerIn == doctest::Approx(94.5));

    // Pulleys and the mount offset are untouched.
    CHECK(lifted.frontPulleyTeeth == 20.0);
    CHECK(lifted.rearPulleyTeeth  == 28.0);
    CHECK(lifted.mountOffsetIn    == doctest::Approx(0.5));

    // The tilt it costs: 0.8 mm rear high, 0.16 deg nose down.
    const ChassisAttitude att = ComputeChassisAttitude(lifted);
    CHECK(att.rearHighIn * k_MmPerIn == doctest::Approx(0.8));
    CHECK(att.tiltDeg                == doctest::Approx(0.1594).epsilon(1e-3));
}

TEST_CASE("A keep-pulleys lift leaves the front and rear surface speeds matched")
{
    // K_sys = wheelRadius / (gearbox * pulleyRatio). Scaling both wheels by the
    // same factor on the same pulleys keeps K_front == K_rear.
    const DrivetrainConfig lifted = LiftKeepingPulleys(OldWheels(), 2.0 / k_MmPerIn);
    const SimOutput sim = Simulate(lifted);

    REQUIRE(sim.valid);
    CHECK(sim.kFront == doctest::Approx(sim.kRear));
    CHECK(sim.tangMismatchPct == doctest::Approx(0.0).epsilon(1e-9));
    CHECK_FALSE(sim.velMismatch);
}

TEST_CASE("The front-lift band inside a 1 mm tilt tolerance is +/- 2.5 mm on the stock setup")
{
    // rearHigh(h) = s * (frontRadius + h) - mountOffset, s = 1.4 - 1 = 0.4
    //             = 0.4 * (31.75 + h) - 12.7 = 0.4 * h      (mm)
    // |0.4 * h| <= 1.0  ->  h from -2.5 mm to +2.5 mm
    double lo = 0.0, hi = 0.0;
    REQUIRE(TiltLiftBandIn(OldWheels(), 1.0 / k_MmPerIn, lo, hi));

    CHECK(lo * k_MmPerIn == doctest::Approx(-2.5));
    CHECK(hi * k_MmPerIn == doctest::Approx(2.5));

    // The ends of the band sit exactly on the tolerance.
    const ChassisAttitude atHi = ComputeChassisAttitude(LiftKeepingPulleys(OldWheels(), hi));
    CHECK(atHi.rearHighIn * k_MmPerIn == doctest::Approx(1.0));
}

TEST_CASE("Equal front and rear pulley ratios have no tilt band: a lift never changes the tilt")
{
    DrivetrainConfig cfg = OldWheels();
    cfg.rearPulleyTeeth = cfg.frontPulleyTeeth;   // 20 / 30 both ends

    double lo = 0.0, hi = 0.0;
    CHECK_FALSE(TiltLiftBandIn(cfg, 1.0 / k_MmPerIn, lo, hi));
}

TEST_CASE("Tilt geometry does not change the spin-up simulation")
{
    // Wheelbase, stations and the allow-tilt toggle are chassis geometry only.
    DrivetrainConfig a = NewWheels();
    DrivetrainConfig b = NewWheels();
    b.wheelbaseIn        = 20.0;
    b.stations[0].aheadIn = 5.0;
    b.allowTilt          = true;
    b.tiltTolIn          = 0.5;

    const SimOutput simA = Simulate(a);
    const SimOutput simB = Simulate(b);
    REQUIRE(simA.valid);
    REQUIRE(simB.valid);
    CHECK(simA.front.topSpeedMph == simB.front.topSpeedMph);
    CHECK(simA.rear.peakAccelG   == simB.rear.peakAccelG);
}
