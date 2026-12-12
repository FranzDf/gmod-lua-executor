local ply = LocalPlayer()
if !IsValid(ply) then return end
print(ply:Nick(), game.GetMap())
