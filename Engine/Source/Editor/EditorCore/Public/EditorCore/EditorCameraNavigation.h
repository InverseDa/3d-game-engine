#pragma once

#include "Math/MathUtility.h"
#include "Math/Matrix.h"
#include "Math/Quaternion.h"
#include "Platform/PlatformEvents.h"

#include <cmath>

namespace LE
{

class FEditorCameraNavigation
{
public:
    static constexpr float MinMoveSpeed = 0.25f;
    static constexpr float MaxMoveSpeed = 50.0f;

    void Start(const Math::Matrix4f& AuthoredCameraToWorld) noexcept { CameraToWorld = AuthoredCameraToWorld; }

    const Math::Matrix4f& GetCameraToWorld() const noexcept { return CameraToWorld; }

    float GetMoveSpeed() const noexcept { return MoveSpeed; }

    void SetMoveSpeed(const float Speed) noexcept
    {
        if (Math::IsFinite(Speed))
        {
            MoveSpeed = Math::Clamp(Speed, MinMoveSpeed, MaxMoveSpeed);
        }
    }

    void AdjustMoveSpeedByWheel(const float WheelDeltaY) noexcept
    {
        if (!Math::IsFinite(WheelDeltaY) || WheelDeltaY == 0.0f)
        {
            return;
        }
        const float Factor = std::pow(1.15f, Math::Clamp(WheelDeltaY, -10.0f, 10.0f));
        SetMoveSpeed(MoveSpeed * Factor);
    }

    // Repositions the editor camera to frame TargetCenter at a distance derived from BoundingRadius.
    void FocusTarget(const Math::Vector3f& TargetCenter, const float BoundingRadius) noexcept
    {
        if (!Math::IsFinite(TargetCenter[0]) || !Math::IsFinite(TargetCenter[1]) || !Math::IsFinite(TargetCenter[2]))
        {
            return;
        }
        Math::Vector3f Forward = Column(2) * -1.0f;
        if (Forward.LengthSquared() < 1e-6f)
        {
            Forward = Math::Vector3f(-0.45f, -0.35f, -0.82f);
        }
        Forward = Forward.Normalized();
        const Math::Vector3f Back = Forward * -1.0f;
        const Math::Vector3f WorldUp(0.0f, 1.0f, 0.0f);
        Math::Vector3f Right = Math::Vector3f::Cross(WorldUp, Back);
        if (Right.LengthSquared() < 1e-6f)
        {
            Right = Math::Vector3f(1.0f, 0.0f, 0.0f);
        }
        else
        {
            Right = Right.Normalized();
        }
        const Math::Vector3f Up = Math::Vector3f::Cross(Back, Right).Normalized();

        const float SafeRadius = Math::IsFinite(BoundingRadius) && BoundingRadius > 0.0f ? BoundingRadius : 0.75f;
        const float Distance = Math::Clamp(SafeRadius * 2.8f, 1.5f, 50.0f);
        const Math::Vector3f Position = TargetCenter + Back * Distance;

        CameraToWorld = Math::Matrix4f::Identity();
        SetColumn(0, Right);
        SetColumn(1, Up);
        SetColumn(2, Back);
        SetColumn(3, Position);
    }

    bool Update(const FPlatformInputFrame& Input, const double DeltaSeconds) noexcept
    {
        const float ForwardAxis = ToAxis(Input, EPlatformKey::W, EPlatformKey::S);
        const float RightAxis = ToAxis(Input, EPlatformKey::D, EPlatformKey::A);
        const bool bLook = Input.MouseDeltaX != 0 || Input.MouseDeltaY != 0;
        const bool bMove = (ForwardAxis != 0.0f || RightAxis != 0.0f) && Math::IsFinite(DeltaSeconds) && DeltaSeconds > 0.0;
        if (!bLook && !bMove)
        {
            return false;
        }

        if (bLook)
        {
            Look(Input.MouseDeltaX, Input.MouseDeltaY);
        }
        if (bMove)
        {
            const Math::Vector3f Direction = (Column(2) * -ForwardAxis + Column(0) * RightAxis).Normalized();
            const float Step = MoveSpeed * static_cast<float>(Math::Min(DeltaSeconds, MaxMoveSeconds));
            SetColumn(3, Column(3) + Direction * Step);
        }
        return true;
    }

private:
    static float ToAxis(const FPlatformInputFrame& Input, const EPlatformKey Positive, const EPlatformKey Negative) noexcept
    {
        return static_cast<float>(Input.IsKeyDown(Positive)) - static_cast<float>(Input.IsKeyDown(Negative));
    }

    Math::Vector3f Column(const std::size_t Index) const noexcept
    {
        return Math::Vector3f(CameraToWorld(0, Index), CameraToWorld(1, Index), CameraToWorld(2, Index));
    }

    void SetColumn(const std::size_t Index, const Math::Vector3f& Value) noexcept
    {
        CameraToWorld(0, Index) = Value[0];
        CameraToWorld(1, Index) = Value[1];
        CameraToWorld(2, Index) = Value[2];
    }

    void Look(const int64 DeltaX, const int64 DeltaY) noexcept
    {
        constexpr float PitchLimit = 1.55334306f; // 89 degrees
        constexpr double FullTurn = 6.283185307179586;
        const Math::Vector3f WorldUp(0.0f, 1.0f, 0.0f);
        const float YawAngle = static_cast<float>(std::remainder(-MouseSensitivity * static_cast<double>(DeltaX), FullTurn));
        const auto Yaw = Math::Quaternionf::FromAxisAngle(WorldUp, YawAngle);
        Math::Vector3f Back = Yaw.RotateVector(Column(2)).Normalized();
        Math::Vector3f Right = Yaw.RotateVector(Column(0));
        if (DeltaY != 0)
        {
            const float CurrentPitch = std::asin(Math::Clamp(-Back[1], -1.0f, 1.0f));
            const float TargetPitch = Math::Clamp(CurrentPitch - static_cast<float>(MouseSensitivity * static_cast<double>(DeltaY)), -PitchLimit, PitchLimit);
            Math::Vector3f PitchAxis = Math::Vector3f::Cross(WorldUp, Back).Normalized();
            if (PitchAxis.LengthSquared() == 0.0f)
            {
                PitchAxis = Right.Normalized();
            }
            const auto Pitch = Math::Quaternionf::FromAxisAngle(PitchAxis, TargetPitch - CurrentPitch);
            Back = Pitch.RotateVector(Back).Normalized();
            Right = Pitch.RotateVector(Right);
        }

        const Math::Vector3f Up = Math::Vector3f::Cross(Back, Right).Normalized();
        SetColumn(0, Math::Vector3f::Cross(Up, Back));
        SetColumn(1, Up);
        SetColumn(2, Back);
    }

    float MoveSpeed = 3.0f;
    static constexpr double MaxMoveSeconds = 0.05;
    static constexpr double MouseSensitivity = 0.0025;
    Math::Matrix4f CameraToWorld = Math::Matrix4f::Identity();
};

} // namespace LE
