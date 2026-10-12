#pragma once

#include <cmath>

namespace math {

constexpr float pi = 3.14159265358979323846f;
inline float radians(float degrees) { return degrees * pi / 180.0f; }

struct Vec3 { float x, y, z; };
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
inline float dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}
inline Vec3 normalize(Vec3 v) {
    float length = std::sqrt(dot(v, v));
    return {v.x/length, v.y/length, v.z/length};
}

struct Matrix4 {
    float elements[16]{};
    float& at(int row, int column) { return elements[column*4+row]; }
    float at(int row, int column) const { return elements[column*4+row]; }
    static Matrix4 identity();
    static Matrix4 translation(float x, float y, float z);
    static Matrix4 scale(float x, float y, float z);
    static Matrix4 rotationX(float angle);
    static Matrix4 rotationY(float angle);
    static Matrix4 rotationZ(float angle);
    static Matrix4 lookAt(Vec3 eye, Vec3 target, Vec3 up);
    static Matrix4 perspective(float fieldOfView, float aspect, float nearPlane, float farPlane);
    static Matrix4 orthographic(float halfHeight, float aspect, float nearPlane, float farPlane);
};

inline Matrix4 Matrix4::identity() {
    Matrix4 result;
    for (int i=0; i<4; ++i) result.at(i,i) = 1;
    return result;
}
inline Matrix4 operator*(const Matrix4& a, const Matrix4& b) {
    Matrix4 result;
    for (int row=0; row<4; ++row)
        for (int column=0; column<4; ++column)
            for (int k=0; k<4; ++k)
                result.at(row,column) += a.at(row,k)*b.at(k,column);
    return result;
}
inline Matrix4 Matrix4::translation(float x, float y, float z) {
    Matrix4 result = identity();
    result.at(0,3)=x; result.at(1,3)=y; result.at(2,3)=z;
    return result;
}
inline Matrix4 Matrix4::scale(float x, float y, float z) {
    Matrix4 result = identity();
    result.at(0,0)=x; result.at(1,1)=y; result.at(2,2)=z;
    return result;
}
inline Matrix4 Matrix4::rotationX(float angle) {
    Matrix4 result = identity();
    float c=std::cos(angle), s=std::sin(angle);
    result.at(1,1)=c; result.at(1,2)=-s;
    result.at(2,1)=s; result.at(2,2)=c;
    return result;
}
inline Matrix4 Matrix4::rotationY(float angle) {
    Matrix4 result = identity();
    float c=std::cos(angle), s=std::sin(angle);
    result.at(0,0)=c; result.at(0,2)=s;
    result.at(2,0)=-s; result.at(2,2)=c;
    return result;
}
inline Matrix4 Matrix4::rotationZ(float angle) {
    Matrix4 result = identity();
    float c=std::cos(angle), s=std::sin(angle);
    result.at(0,0)=c; result.at(0,1)=-s;
    result.at(1,0)=s; result.at(1,1)=c;
    return result;
}
inline Matrix4 Matrix4::lookAt(Vec3 eye, Vec3 target, Vec3 up) {
    Vec3 forward = normalize(target-eye);
    Vec3 right = normalize(cross(forward, up));
    Vec3 vertical = cross(right, forward);
    Matrix4 result = identity();
    result.at(0,0)=right.x; result.at(0,1)=right.y; result.at(0,2)=right.z;
    result.at(1,0)=vertical.x; result.at(1,1)=vertical.y; result.at(1,2)=vertical.z;
    result.at(2,0)=-forward.x; result.at(2,1)=-forward.y; result.at(2,2)=-forward.z;
    result.at(0,3)=-dot(right,eye);
    result.at(1,3)=-dot(vertical,eye);
    result.at(2,3)=dot(forward,eye);
    return result;
}

inline Matrix4 Matrix4::perspective(float fieldOfView, float aspect, float nearPlane, float farPlane) {
    float f = 1.0f/std::tan(fieldOfView/2.0f);
    Matrix4 result;
    result.at(0,0)=f/aspect;
    result.at(1,1)=-f;
    result.at(2,2)=farPlane/(nearPlane-farPlane);
    result.at(2,3)=farPlane*nearPlane/(nearPlane-farPlane);
    result.at(3,2)=-1;
    return result;
}
inline Matrix4 Matrix4::orthographic(float halfHeight, float aspect, float nearPlane, float farPlane) {
    Matrix4 result = identity();
    result.at(0,0)=1.0f/(halfHeight*aspect);
    result.at(1,1)=-1.0f/halfHeight;
    result.at(2,2)=1.0f/(nearPlane-farPlane);
    result.at(2,3)=nearPlane/(nearPlane-farPlane);
    return result;
}

}
