# The operator helper holds the checked server path, role and ledger identity.
# The game login is sufficient for discovery and all repeat installations.
# Scope an explicit administrator passfile to the helper process. In
# particular, a successful restart or automatic rollback must not pass
# this environment variable on to the room supervisor or game workers.
$script:coinAdminFile=$null
if($CoinAdminPassfile){
    $script:coinAdminFile=$env:PGPASSFILE
    $env:PGPASSFILE=$null
    if([string]::IsNullOrWhiteSpace($script:coinAdminFile)){throw '未指定管理员专用文件。'}
}

function Invoke-CoinSetup([string[]]$Options) {
    try {
        if($CoinAdminPassfile){$env:PGPASSFILE=$script:coinAdminFile}
        & $coinSetup @Options
        if($LASTEXITCODE -ne 0){throw '账本操作未确认成功。请保留原库和私有目录，检查本机管理员权限及其他数据库连接。'}
    } finally {
        if($CoinAdminPassfile){$env:PGPASSFILE=$null}
    }
}

function Test-CoinUpgrade {
    if($UpgradeCoins -and (!$EnableCoins -or !$coinInstalled -or $MapCoins -or $Restore -or $Plan)){
        throw '--upgrade-coins 仅适用于已备份的原服本机永久账本，不能用于首次建库、预检或还原。'
    }
    if(!$coinInstalled){
        if($Plan -and $env:GOLDCRAFT_CSO_PERSISTENCE_ROOT){Write-Host '外置账本由原管理员单独核验，本次检查只覆盖游戏文件。'}
        return $false
    }
    if($env:GOLDCRAFT_CSO_PERSISTENCE_ROOT){throw '发现本机和外置两套账本配置，请先核实原服使用的配置。'}
    $details=& $coinSetup --check $target
    $code=$LASTEXITCODE
    if($code -eq 0){return $false}
    if($code -ne 2){throw '原账本核验失败。请检查服务、端口、权限、账本标识和表结构。原服和数据库均已保留。'}
    if($Plan){
        Write-Host '检测到旧版永久金币库。确认备份原库和 .bingsang-coins 后，再运行更新程序开通扣款。'
        return $true
    }
    if(!$EnableCoins){throw '旧库需要开通附魔扣款。请备份原库后运行本次一键更新程序。'}
    Write-Host '原永久金币库需要升级，才能购买或升级附魔。原余额、道具和流水都会保留。'
    if(!$UpgradeCoins){
        if([Console]::IsInputRedirected){throw '请备份原库，确认其他服务器已停用该库，再加 --upgrade-coins 运行。'}
        $reply=Read-Host '请先备份 PostgreSQL 原库及 .bingsang-coins，关闭共用此库的其他服。已完成请按 Y 回车，继续停服并升级'
        if($reply -notmatch '^(y|yes)$'){throw '已取消。没有停服、改动游戏文件或升级账本。'}
    }
    return $true
}

function Invoke-CoinUpgrade {
    if(!$coinUpgrade){return}
    Assert-UpdateStopped $target
    if(!(Test-Path -LiteralPath $coinDirectory -PathType Container) -or
       (Hash $coinSetup) -cne $coinSetupPin){throw '账本目录或升级工具已变化，已取消升级。'}
    $options=@('--upgrade',$target,[string]$CoinPort,$CoinAdmin)
    if($CoinAdminPassfile){$options+='--admin-passfile'}else{$options+='--remember-admin'}
    Write-Host '正在原库开通金币扣款和退款。若提示密码，请输入本机数据库管理员密码，输入时不回显。'
    Invoke-CoinSetup -Options $options
    Write-Host '原永久金币库已核验，附魔扣款和退款可用。可在开服后用 csol_coin_status 检查。'
}
