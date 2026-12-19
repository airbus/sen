// === Situation.cs ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen.Util
{
    /// <summary>
    /// Sen's SpatialAlgorithm, by value, which is also the RPR spatial's key. 5 to 8 are body-referenced.
    /// </summary>
    public enum SpatialAlgorithm
    {
        /// <summary>Static: no motion; extrapolation holds the position and orientation.</summary>
        DrStatic = 0,
        /// <summary>FPW: the spatial carries a velocity in ECEF.</summary>
        DrFPW = 1,
        /// <summary>RPW: the spatial carries a velocity in ECEF and an angular velocity in the body axes.</summary>
        DrRPW = 2,
        /// <summary>RVW: RPW's fields and an acceleration in ECEF.</summary>
        DrRVW = 3,
        /// <summary>FVW: the spatial carries a velocity and an acceleration in ECEF.</summary>
        DrFVW = 4,
        /// <summary>FPB: FPW's fields with the velocity in the body axes.</summary>
        DrFPB = 5,
        /// <summary>RPB: RPW's fields with the velocity in the body axes.</summary>
        DrRPB = 6,
        /// <summary>RVB: RVW's fields with the velocity and acceleration in the body axes.</summary>
        DrRVB = 7,
        /// <summary>FVB: FVW's fields with the velocity and acceleration in the body axes.</summary>
        DrFVB = 8
    }

    /// <summary>
    /// Sen's ReferenceSystem: the algorithm family a <see cref="SpatialPublisher"/> stages, world-centred or
    /// body-centred.
    /// </summary>
    public enum ReferenceSystem
    {
        /// <summary>World-centred: velocity and acceleration in ECEF, the algorithms DrFPW to DrFVW.</summary>
        World = 0,
        /// <summary>Body-centred: velocity and acceleration in the body axes, the algorithms DrFPB to DrFVB.</summary>
        Body = 1
    }

    /// <summary>A position in ECEF, metres.</summary>
    public struct Location
    {
        /// <summary>The ECEF x coordinate, metres.</summary>
        public double X;
        /// <summary>The ECEF y coordinate, metres.</summary>
        public double Y;
        /// <summary>The ECEF z coordinate, metres.</summary>
        public double Z;

        /// <summary>A position from its ECEF coordinates.</summary>
        /// <param name="x">The ECEF x coordinate, metres.</param>
        /// <param name="y">The ECEF y coordinate, metres.</param>
        /// <param name="z">The ECEF z coordinate, metres.</param>
        public Location(double x, double y, double z)
        {
            X = x;
            Y = y;
            Z = z;
        }
    }

    /// <summary>
    /// A position on the WGS84 ellipsoid: latitude and longitude in degrees, altitude in metres. Nothing is checked
    /// here; <see cref="Reckon.ToSituation"/> refuses a latitude or a longitude out of range.
    /// </summary>
    public struct GeodeticWorldLocation
    {
        /// <summary>The geodetic latitude, degrees, -90 to 90 as Sen's LatitudeDegrees takes it.</summary>
        public double Latitude;
        /// <summary>The longitude, degrees, -180 to 180 as Sen's LongitudeDegrees takes it.</summary>
        public double Longitude;
        /// <summary>The height above the WGS84 ellipsoid, metres.</summary>
        public double Altitude;

        /// <summary>A position from its latitude, longitude and altitude.</summary>
        /// <param name="latitude">The geodetic latitude, degrees, -90 to 90.</param>
        /// <param name="longitude">The longitude, degrees, -180 to 180.</param>
        /// <param name="altitude">The height above the WGS84 ellipsoid, metres.</param>
        public GeodeticWorldLocation(double latitude, double longitude, double altitude)
        {
            Latitude = latitude;
            Longitude = longitude;
            Altitude = altitude;
        }
    }

    /// <summary>
    /// The Euler angles of the body axes (x forward, y right, z down), radians: against ECEF in a
    /// <see cref="Situation"/>, against North-East-Down in a <see cref="GeodeticSituation"/>.
    /// </summary>
    public struct Orientation
    {
        /// <summary>The yaw of the body axes against the situation's frame, radians.</summary>
        public float Psi;
        /// <summary>The pitch of the body axes against the situation's frame, radians.</summary>
        public float Theta;
        /// <summary>The bank of the body axes against the situation's frame, radians.</summary>
        public float Phi;

        /// <summary>Euler angles from psi, theta and phi.</summary>
        /// <param name="psi">The yaw, radians.</param>
        /// <param name="theta">The pitch, radians.</param>
        /// <param name="phi">The bank, radians.</param>
        public Orientation(float psi, float theta, float phi)
        {
            Psi = psi;
            Theta = theta;
            Phi = phi;
        }
    }

    /// <summary>
    /// A velocity, metres per second, in the frame of the situation that holds it: ECEF or the body axes in a
    /// <see cref="Situation"/>, North-East-Down in a <see cref="GeodeticSituation"/>.
    /// </summary>
    public struct Velocity
    {
        /// <summary>
        /// The component along the frame's x axis (ECEF x, body forward or North), metres per second.
        /// </summary>
        public float X;
        /// <summary>The component along the frame's y axis (ECEF y, body right or East), metres per second.</summary>
        public float Y;
        /// <summary>The component along the frame's z axis (ECEF z, body down or Down), metres per second.</summary>
        public float Z;

        /// <summary>A velocity from its x, y and z components.</summary>
        /// <param name="x">The component along the frame's x axis, metres per second.</param>
        /// <param name="y">The component along the frame's y axis, metres per second.</param>
        /// <param name="z">The component along the frame's z axis, metres per second.</param>
        public Velocity(float x, float y, float z)
        {
            X = x;
            Y = y;
            Z = z;
        }
    }

    /// <summary>
    /// An acceleration, metres per second squared, in the frame of the situation that holds it: ECEF or the body axes
    /// in a <see cref="Situation"/>, North-East-Down in a <see cref="GeodeticSituation"/>.
    /// </summary>
    public struct Acceleration
    {
        /// <summary>
        /// The component along the frame's x axis (ECEF x, body forward or North), metres per second squared.
        /// </summary>
        public float X;
        /// <summary>
        /// The component along the frame's y axis (ECEF y, body right or East), metres per second squared.
        /// </summary>
        public float Y;
        /// <summary>
        /// The component along the frame's z axis (ECEF z, body down or Down), metres per second squared.
        /// </summary>
        public float Z;

        /// <summary>An acceleration from its x, y and z components.</summary>
        /// <param name="x">The component along the frame's x axis, metres per second squared.</param>
        /// <param name="y">The component along the frame's y axis, metres per second squared.</param>
        /// <param name="z">The component along the frame's z axis, metres per second squared.</param>
        public Acceleration(float x, float y, float z)
        {
            X = x;
            Y = y;
            Z = z;
        }
    }

    /// <summary>An angular velocity, radians per second, in the body axes (x forward, y right, z down).</summary>
    public struct AngularVelocity
    {
        /// <summary>The rate about the body's x axis (forward), radians per second.</summary>
        public float X;
        /// <summary>The rate about the body's y axis (right), radians per second.</summary>
        public float Y;
        /// <summary>The rate about the body's z axis (down), radians per second.</summary>
        public float Z;

        /// <summary>An angular velocity from its x, y and z components.</summary>
        /// <param name="x">The rate about the body's x axis, radians per second.</param>
        /// <param name="y">The rate about the body's y axis, radians per second.</param>
        /// <param name="z">The rate about the body's z axis, radians per second.</param>
        public AngularVelocity(float x, float y, float z)
        {
            X = x;
            Y = y;
            Z = z;
        }
    }

    /// <summary>
    /// An angular acceleration, radians per second squared, in the body axes (x forward, y right, z down).
    /// </summary>
    public struct AngularAcceleration
    {
        /// <summary>The acceleration about the body's x axis (forward), radians per second squared.</summary>
        public float X;
        /// <summary>The acceleration about the body's y axis (right), radians per second squared.</summary>
        public float Y;
        /// <summary>The acceleration about the body's z axis (down), radians per second squared.</summary>
        public float Z;

        /// <summary>An angular acceleration from its x, y and z components.</summary>
        /// <param name="x">The acceleration about the body's x axis, radians per second squared.</param>
        /// <param name="y">The acceleration about the body's y axis, radians per second squared.</param>
        /// <param name="z">The acceleration about the body's z axis, radians per second squared.</param>
        public AngularAcceleration(float x, float y, float z)
        {
            X = x;
            Y = y;
            Z = z;
        }
    }

    /// <summary>
    /// Sen's Situation: position and orientation in ECEF; velocity and acceleration in ECEF for a world-referenced
    /// algorithm and in the body axes for a body-referenced one; angular velocity and acceleration in the body axes.
    /// </summary>
    public struct Situation
    {
        /// <summary>When true, the entity is frozen: extrapolation does not move it.</summary>
        public bool IsFrozen;

        /// <summary>The instant the values hold at.</summary>
        public TimeStamp TimeStamp;

        /// <summary>The position in ECEF, metres.</summary>
        public Location WorldLocation;
        /// <summary>The body axes' orientation against ECEF, radians.</summary>
        public Orientation Orientation;
        /// <summary>
        /// The velocity, metres per second: in ECEF for a world-referenced algorithm, in the body axes for a
        /// body-referenced one.
        /// </summary>
        public Velocity VelocityVector;
        /// <summary>The angular velocity, radians per second, in the body axes.</summary>
        public AngularVelocity AngularVelocity;
        /// <summary>
        /// The acceleration, metres per second squared: in ECEF for a world-referenced algorithm, in the body axes for
        /// a body-referenced one.
        /// </summary>
        public Acceleration AccelerationVector;
        /// <summary>The angular acceleration, radians per second squared, in the body axes.</summary>
        public AngularAcceleration AngularAcceleration;
    }

    /// <summary>
    /// Sen's GeodeticSituation: latitude, longitude and altitude, the orientation against North-East-Down, velocity and
    /// acceleration against North-East-Down, angular velocity and acceleration in the body axes.
    /// </summary>
    public struct GeodeticSituation
    {
        /// <summary>When true, the entity is frozen: extrapolation does not move it.</summary>
        public bool IsFrozen;

        /// <summary>The instant the values hold at.</summary>
        public TimeStamp TimeStamp;

        /// <summary>
        /// The position: latitude and longitude in degrees, altitude above the WGS84 ellipsoid in metres.
        /// </summary>
        public GeodeticWorldLocation WorldLocation;
        /// <summary>The body axes' orientation against North-East-Down, radians.</summary>
        public Orientation Orientation;
        /// <summary>The velocity, metres per second, against North-East-Down.</summary>
        public Velocity VelocityVector;
        /// <summary>The angular velocity, radians per second, in the body axes.</summary>
        public AngularVelocity AngularVelocity;
        /// <summary>The acceleration, metres per second squared, against North-East-Down.</summary>
        public Acceleration AccelerationVector;
        /// <summary>The angular acceleration, radians per second squared, in the body axes.</summary>
        public AngularAcceleration AngularAcceleration;
    }
}
