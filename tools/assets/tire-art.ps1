# 在电脑上生成车况页的静态像素和中文标签，屏板不需要解码原图或加载中文字体。
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
$base=Resolve-Path "$PSScriptRoot/../.."
$out=[IO.StreamWriter]::new("$base/firmware/DialBridge/TireArt.h",$false,[Text.UTF8Encoding]::new($false))
function Write-Pixels($name,$width,$height,$caption){
  $b=[Drawing.Bitmap]::new($width,$height)
  $g=[Drawing.Graphics]::FromImage($b)
  $g.Clear([Drawing.Color]::Black)
  if($caption){
    $g.TextRenderingHint=[Drawing.Text.TextRenderingHint]::AntiAliasGridFit
    $f=[Drawing.Font]::new("Microsoft YaHei UI",16,[Drawing.FontStyle]::Bold,[Drawing.GraphicsUnit]::Pixel)
    $sz=$g.MeasureString($caption,$f)
    $g.DrawString($caption,$f,[Drawing.Brushes]::White,($width-$sz.Width)/2,($height-$sz.Height)/2)
    $f.Dispose()
  }else{
    $src=[Drawing.Bitmap]::FromFile("$base/assets/model3-top.png")
    $g.InterpolationMode=[Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.DrawImage($src,0,0,$width,$height)
    $src.Dispose()
  }
  $g.Dispose()
  $out.WriteLine("static const uint8_t $name[] = {")
  for($y=0;$y -lt $height;$y++){
    $row=for($x=0;$x -lt $width;$x++){
      $c=$b.GetPixel($x,$y)
      if($caption){$c.R}else{
        $v=(([int]$c.R -shr 3) -shl 11) -bor (([int]$c.G -shr 2) -shl 5) -bor ([int]$c.B -shr 3)
        $v -band 255
        $v -shr 8
      }
    }
    $out.WriteLine(($row -join ',')+',')
  }
  $out.WriteLine('};')
  $b.Dispose()
}
try{
  Write-Pixels carTop 168 252 ''
  Write-Pixels frontLabel 76 24 '前电机'
  Write-Pixels rearLabel 76 24 '后电机'
}finally{$out.Dispose()}
