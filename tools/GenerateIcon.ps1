param([Parameter(Mandatory=$true)][string]$InputPath,[Parameter(Mandatory=$true)][string]$OutputPath)
Add-Type -AssemblyName System.Drawing
$source=[System.Drawing.Image]::FromFile((Resolve-Path $InputPath).Path)
$frames=New-Object System.Collections.Generic.List[byte[]]
try {
 foreach($size in @(16,24,32,48,64,256)){
  $bitmap=New-Object System.Drawing.Bitmap($size,$size,[System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $graphics=[System.Drawing.Graphics]::FromImage($bitmap)
  try {
   $graphics.Clear([System.Drawing.Color]::Transparent)
   $graphics.InterpolationMode=[System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
   $graphics.SmoothingMode=[System.Drawing.Drawing2D.SmoothingMode]::HighQuality
   # Square crop around the necromancer (fractions of the splash picture), so the icon is not squashed.
   $side=[int]($source.Width*0.228)
   $crop=New-Object System.Drawing.Rectangle([int]($source.Width*0.376),[int]($source.Height*0.16),$side,$side)
   $target=New-Object System.Drawing.Rectangle(0,0,$size,$size)
   $graphics.DrawImage($source,$target,$crop,[System.Drawing.GraphicsUnit]::Pixel)
   $memory=New-Object System.IO.MemoryStream
   try {$bitmap.Save($memory,[System.Drawing.Imaging.ImageFormat]::Png);$frames.Add($memory.ToArray())} finally {$memory.Dispose()}
  } finally {$graphics.Dispose();$bitmap.Dispose()}
 }
} finally {$source.Dispose()}
$stream=New-Object System.IO.FileStream($OutputPath,[System.IO.FileMode]::Create,[System.IO.FileAccess]::Write)
$writer=New-Object System.IO.BinaryWriter($stream)
try {
 $writer.Write([UInt16]0);$writer.Write([UInt16]1);$writer.Write([UInt16]$frames.Count)
 $offset=6+16*$frames.Count
 for($i=0;$i -lt $frames.Count;$i++){
  $size=@(16,24,32,48,64,256)[$i];$dimension=if($size -eq 256){0}else{$size}
  $writer.Write([byte]$dimension);$writer.Write([byte]$dimension);$writer.Write([byte]0);$writer.Write([byte]0)
  $writer.Write([UInt16]1);$writer.Write([UInt16]32);$writer.Write([UInt32]$frames[$i].Length);$writer.Write([UInt32]$offset)
  $offset+=$frames[$i].Length
 }
 foreach($frame in $frames){$writer.Write($frame)}
} finally {$writer.Dispose();$stream.Dispose()}
