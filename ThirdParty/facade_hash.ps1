# The facade's source hash, as RammsRtps.Build.cs computes it (FacadeHash there): SHA-256
# over every file under ramms_rtps_native (hidden ones included; none under a folder or named
# with a leading dot, such as .vs or .clang-format), in ordinal order of the '/'-separated
# relative path, each as its path, a newline, then its bytes. Keep the two in step.
function Get-FacadeHash([string] $facadeDir) {
  $root = (Resolve-Path $facadeDir).Path.TrimEnd('\', '/')
  $rels = [System.Collections.Generic.List[string]]::new()
  Get-ChildItem -Path $root -Recurse -File -Force |
    ForEach-Object { $_.FullName.Substring($root.Length + 1).Replace('\', '/') } |
    Where-Object { -not ($_.Split('/') | Where-Object { $_.StartsWith('.') }) } |
    ForEach-Object { $rels.Add($_) }
  $rels.Sort([System.StringComparer]::Ordinal)
  $stream = New-Object System.IO.MemoryStream
  foreach ($rel in $rels) {
    $pathBytes = [System.Text.Encoding]::UTF8.GetBytes($rel + "`n")
    $stream.Write($pathBytes, 0, $pathBytes.Length)
    $bytes = [System.IO.File]::ReadAllBytes((Join-Path $root $rel))
    $stream.Write($bytes, 0, $bytes.Length)
  }
  $sha = [System.Security.Cryptography.SHA256]::Create()
  $hash = $sha.ComputeHash($stream.ToArray())
  return ([System.BitConverter]::ToString($hash)).Replace("-", "").ToLowerInvariant()
}
