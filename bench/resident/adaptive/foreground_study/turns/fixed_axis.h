// Quaternion spherical interpolation for the zero-pitch, camera-only
// control. Keep the endpoint arithmetic in render.cpp for both paths.
#pragma once
#include <cmath>

struct FixedAxis {
    bool inside;
    double m[3][3]{};

    FixedAxis(float time, int shift, int roll, int width, float focal)
        : inside(time != -.5f && time != .5f) {
        if (!inside)
            return;
        const double yaw = std::atan(shift * .5 / focal);
        const double spin = roll * (.5 / width);
        const double cy = std::cos(yaw), sy = std::sin(yaw);
        const double cr = std::cos(spin), sr = std::sin(spin);
        // A^-1 B = Rz(spin) Ry(2 yaw) Rz(spin). The x component
        // of this quaternion cancels by symmetry.
        const double qy = sy, qz = cy * sr, qw = cy * cr;
        const double n = std::sqrt(qy * qy + qz * qz);
        const double angle = 2 * (time + .5) * std::atan2(n, qw);
        const double y = n ? qy / n : 0, z = n ? qz / n : 0;
        const double t = std::cos(angle), v = std::sin(angle), w = 1 - t;
        const double d[3][3] = {
            {t, -z * v, y * v},
            {z * v, t + w * y * y, w * y * z},
            {-y * v, w * y * z, t + w * z * z},
        };
        // Apply the starting pose A = Ry(-yaw) Rz(-spin).
        for (int k = 0; k < 3; k++) {
            double a = cr * d[0][k] + sr * d[1][k];
            m[0][k] = cy * a - sy * d[2][k];
            m[1][k] = -sr * d[0][k] + cr * d[1][k];
            m[2][k] = sy * a + cy * d[2][k];
        }
    }

    void apply(float x, float y, float &X, float &Y, float &Z) const {
        if (inside) {
            X = float(m[0][0] * x + m[0][1] * y + m[0][2]);
            Y = float(m[1][0] * x + m[1][1] * y + m[1][2]);
            Z = float(m[2][0] * x + m[2][1] * y + m[2][2]);
        }
    }
};
