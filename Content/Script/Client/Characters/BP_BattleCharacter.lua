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
local BattleInProgress = UE.EBattleMatchPhase.InProgress

local FireMontage = UE.UObject.Load(
    "/Game/Variant_Shooter/Anims/FP_Rifle_Shoot_Montage")
local ReloadSequence = UE.UObject.Load(
    "/Game/Characters/Mannequins/Anims/Rifle/MM_Rifle_Reload")

local function getLocalRoundId(self, requiredPhase)
    if not self:IsLocallyControlled() then
        return
    end

    local controller = self:GetController()
    if not controller or controller:IsBattleMenuBlockingInput() then
        return
    end

    local state = Gameplay.GetGameState(self)
    if not state or (requiredPhase and state.MatchPhase ~= requiredPhase) then
        return
    end

    local roundId = state.RoundIdentity.RoundId
    if roundId > 0 then
        return roundId
    end
end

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
    if now < (self.NextFireTime or 0) then
        return
    end

    local weapon, definition, anim = getCombatContext(self)
    if not weapon or weapon:GetMagazineAmmo() <= 0 or self:IsSprinting() then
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
        roundId, 0, self.LocalShotId,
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
    local roundId = getLocalRoundId(self, BattleInProgress)
    local definition = self.WeaponDefinition
    if roundId and definition then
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
end

function M:ContinueFiring()
    local roundId = getLocalRoundId(self, BattleInProgress)
    local definition = self.WeaponDefinition
    local controller = self:GetController()
    if not roundId or roundId ~= self.AutoFireRoundId or not definition or not definition.bFullAuto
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
    local roundId = getLocalRoundId(self)
    if not roundId then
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

    self:Server_Reload(roundId, 0, self.LocalReloadId)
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
