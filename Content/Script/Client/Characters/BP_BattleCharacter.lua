--
-- DESCRIPTION
--
-- @COMPANY **
-- @AUTHOR **
-- @DATE ${date} ${time}
--

---@type BP_BattleCharacter_C
local M = UnLua.Class()

local Gameplay = UE.UGameplayStatics
local Math = UE.UKismetMathLibrary
local System = UE.UKismetSystemLibrary
local FireKeyName = "LeftMouseButton"
local DryFireRequestCooldown = 0.15

local function getLifeIndex(self)
    local lifeId = self.LifeId
    return lifeId and lifeId.LifeIndex or 0
end

local FireMontage = UE.UObject.Load(
    "/Game/Variant_Shooter/Anims/FP_Rifle_Shoot_Montage")
local ReloadSequence = UE.UObject.Load(
    "/Game/Characters/Mannequins/Anims/Rifle/MM_Rifle_Reload")

local function getCombatContext(self)
    local weapon = self:GetWeaponComponent()
    local definition = self.WeaponDefinition
    if not weapon or not definition or weapon:IsReloading() then
        return
    end

    local mesh = self.FirstPersonMesh
    local anim = mesh and mesh:GetAnimInstance()
    if anim and self.LocalReloadMontage
        and anim:Montage_IsActive(self.LocalReloadMontage) then
        return
    end

    return weapon, definition, anim
end

local function tryFire(self, roundId, now)
    local weapon, definition, anim = getCombatContext(self)
    if not weapon or self:IsSprinting() then
        return
    end

    if weapon:GetMagazineAmmo() <= 0 then
        -- 空枪：本地立即播放干火音（C++ 负责 0.15s 冷却），开火请求同样限速 0.15s，
        -- 仍由服务器按 NoAmmo 拒绝。
        self:PlayDryFireSound()
        if now >= (self.NextEmptyFireRequestTime or 0) then
            self.NextEmptyFireRequestTime = now + DryFireRequestCooldown
            local origin = self.FirstPersonCameraComponent:K2_GetComponentLocation()
            local direction = Math.GetForwardVector(self:GetBaseAimRotation())
            self:Server_Fire(
                roundId, getLifeIndex(self), (self.LocalShotId or 0) + 1,
                Math.MakeVector_NetQuantize(origin.X, origin.Y, origin.Z),
                Math.MakeVector_NetQuantizeNormal(direction.X, direction.Y, direction.Z))
        end
        return
    end

    if now < (self.NextFireTime or 0) then
        return
    end

    self.NextFireTime = now + definition.FireInterval
    self.LocalShotId = (self.LocalShotId or 0) + 1

    local origin = self.FirstPersonCameraComponent:K2_GetComponentLocation()
    local direction = Math.GetForwardVector(self:GetBaseAimRotation())

    if anim and FireMontage then
        anim:Montage_Play(
            FireMontage, 1.0, UE.EMontagePlayReturnType.MontageLength, 0.0, false)
    end

    self:Server_Fire(
        roundId, getLifeIndex(self), self.LocalShotId,
        Math.MakeVector_NetQuantize(origin.X, origin.Y, origin.Z),
        Math.MakeVector_NetQuantizeNormal(direction.X, direction.Y, direction.Z))
end

local function fireAndSchedule(self, roundId, definition)
    local now = Gameplay.GetTimeSeconds(self)
    tryFire(self, roundId, now)

    if definition.bFullAuto then
        self.AutoFireRoundId = roundId
        local remainingCooldown = (self.NextFireTime or now) - now
        local delay = remainingCooldown > 0 and remainingCooldown or definition.FireInterval
        self.AutoFireTimer = System.K2_SetTimerDelegate({self, M.ContinueFiring}, delay, false)
    end
end

function M:FirePressed()
    local roundId = self:GetLocalCombatRoundId()
    local definition = self.WeaponDefinition
    if roundId > 0 and definition then
        fireAndSchedule(self, roundId, definition)
    end
end

function M:FireReleased()
    self.AutoFireRoundId = nil
    if self.AutoFireTimer then
        System.K2_ClearAndInvalidateTimerHandle(self, self.AutoFireTimer)
        self.AutoFireTimer = nil
    end
end

function M:BP_ReleaseLocalBattleInput()
    self:FireReleased()
    if not self:IsBattleDead() then
        return
    end

    local mesh = self.FirstPersonMesh
    local anim = mesh and mesh:GetAnimInstance()
    if anim then
        if FireMontage then
            anim:Montage_Stop(0.0, FireMontage)
        end
        if self.LocalReloadMontage then
            anim:Montage_Stop(0.0, self.LocalReloadMontage)
        end
    end
    self.LocalReloadMontage = nil
end

function M:ContinueFiring()
    local roundId = self:GetLocalCombatRoundId()
    local definition = self.WeaponDefinition
    local controller = self:GetController()
    if roundId <= 0 or roundId ~= self.AutoFireRoundId or not definition or not definition.bFullAuto
        or not controller or not controller:IsInputKeyDown(UE.EKeys[FireKeyName]) then
        self:FireReleased()
        return
    end

    fireAndSchedule(self, roundId, definition)
end

function M:ReceiveEndPlay()
    self:FireReleased()
end

function M:ReloadPressed()
    local roundId = self:GetLocalCombatRoundId()
    if roundId <= 0 then
        return
    end

    local weapon, definition, anim = getCombatContext(self)
    if not weapon or weapon:GetReserveAmmo() <= 0
        or weapon:GetMagazineAmmo() >= definition.MagazineSize then
        return
    end

    self.LocalReloadId = (self.LocalReloadId or 0) + 1

    if anim and ReloadSequence then
        local playRate = ReloadSequence:GetPlayLength() / self:GetWeaponReloadDuration()
        self.LocalReloadMontage = anim:PlaySlotAnimationAsDynamicMontage(
            ReloadSequence, "Arms", 0.05, 0.10, playRate, 1, -1.0, 0.0)
    end

    self:Server_Reload(roundId, getLifeIndex(self), self.LocalReloadId)
end

UnLua.Input.BindKey(M, FireKeyName, "Pressed", M.FirePressed)
UnLua.Input.BindKey(M, FireKeyName, "Released", M.FireReleased)
UnLua.Input.BindKey(M, "R", "Pressed", M.ReloadPressed)

return M


-- function M:Initialize(Initializer)
-- end

-- function M:UserConstructionScript()
-- end

-- function M:ReceiveBeginPlay()
-- end

-- function M:ReceiveTick(DeltaSeconds)
-- end

-- function M:ReceiveAnyDamage(Damage, DamageType, InstigatedBy, DamageCauser)
-- end

-- function M:ReceiveActorBeginOverlap(OtherActor)
-- end

-- function M:ReceiveActorEndOverlap(OtherActor)
-- end
