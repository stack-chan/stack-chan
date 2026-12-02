$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$network = [Windows.Networking.Connectivity.NetworkInformation,Windows.Networking.Connectivity,ContentType=WindowsRuntime]
$managerType = [Windows.Networking.NetworkOperators.NetworkOperatorTetheringManager,Windows.Networking.NetworkOperators,ContentType=WindowsRuntime]
$resultType = [Windows.Networking.NetworkOperators.NetworkOperatorTetheringOperationResult,Windows.Networking.NetworkOperators,ContentType=WindowsRuntime]
$profile = $network::GetInternetConnectionProfile()
$manager = $managerType::CreateFromConnectionProfile($profile)

function Wait-Operation($operation) {
    $asTask = [System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
        $_.Name -eq 'AsTask' -and $_.IsGenericMethod -and
        $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1'
    }
    $task = $asTask.MakeGenericMethod($resultType).Invoke($null, @($operation))
    $task.GetAwaiter().GetResult()
}

if ($manager.TetheringOperationalState -ne 'Off' -or $manager.ClientCount -ne 0) {
    throw 'Hotspot is already in use'
}
$prior = $manager.GetCurrentAccessPointConfiguration()
$session = New-Object Windows.Networking.NetworkOperators.NetworkOperatorTetheringSessionAccessPointConfiguration
$session.Band = 'TwoPointFourGigahertz'
$session.AuthenticationKind = 'Wpa2'
$session.Ssid = [Console]::ReadLine()
$session.Passphrase = [Console]::ReadLine()
$started = $false
try {
    $result = Wait-Operation ($manager.StartTetheringAsync($session))
    if ($result.Status -ne 'Success') { throw "Hotspot start failed: $($result.Status)" }
    $started = $true
    [Console]::WriteLine('ready')
    [void][Console]::ReadLine()
} finally {
    if ($started) {
        $result = Wait-Operation ($manager.StopTetheringAsync())
        if ($result.Status -ne 'Success') { throw "Hotspot stop failed: $($result.Status)" }
    }
    if ($manager.TetheringOperationalState -ne 'Off') { throw 'Hotspot did not return to Off' }
    $after = $manager.GetCurrentAccessPointConfiguration()
    foreach ($field in @('Band', 'AuthenticationKind', 'Ssid', 'Passphrase')) {
        if ($after.$field -cne $prior.$field) { throw 'Persistent hotspot configuration changed' }
    }
}
