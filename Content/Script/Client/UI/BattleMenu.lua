local M = UnLua.Class()

function M:BP_Continue()
    local controller = self:GetOwningPlayer()
    if controller then
        controller:CloseBattleMenu()
    end
end

function M:BP_RequestExit()
    self:SetExitConfirmationVisible(true)
end

function M:BP_CancelExit()
    self:SetExitConfirmationVisible(false)
end

function M:BP_ConfirmExit()
    local controller = self:GetOwningPlayer()
    if controller then
        controller:ConfirmLeaveBattle()
    end
end

return M
