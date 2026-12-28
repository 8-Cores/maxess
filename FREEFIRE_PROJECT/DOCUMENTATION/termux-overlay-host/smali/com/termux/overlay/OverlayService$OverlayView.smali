.class public Lcom/termux/overlay/OverlayService$OverlayView;
.super Landroid/view/View;
.source "OverlayService.java"

.field private paint:Landroid/graphics/Paint;

.method public constructor <init>(Landroid/content/Context;)V
    .locals 2
    invoke-direct {p0, p1}, Landroid/view/View;-><init>(Landroid/content/Context;)V

    new-instance v0, Landroid/graphics/Paint;
    invoke-direct {v0}, Landroid/graphics/Paint;-><init>()V
    iput-object v0, p0, Lcom/termux/overlay/OverlayService$OverlayView;->paint:Landroid/graphics/Paint;

    const/4 v1, 0x1
    invoke-virtual {v0, v1}, Landroid/graphics/Paint;->setAntiAlias(Z)V

    sget-object v1, Landroid/graphics/Paint$Style;->STROKE:Landroid/graphics/Paint$Style;
    invoke-virtual {v0, v1}, Landroid/graphics/Paint;->setStyle(Landroid/graphics/Paint$Style;)V

    const/high16 v1, 0x40800000
    invoke-virtual {v0, v1}, Landroid/graphics/Paint;->setStrokeWidth(F)V

    const v1, -0xff0100
    invoke-virtual {v0, v1}, Landroid/graphics/Paint;->setColor(I)V
    return-void
.end method

.method protected onDraw(Landroid/graphics/Canvas;)V
    .locals 6
    invoke-super {p0, p1}, Landroid/view/View;->onDraw(Landroid/graphics/Canvas;)V

    move-object v0, p1
    const/high16 v1, 0x42000000
    const/high16 v2, 0x42c80000
    const/high16 v3, 0x437a0000
    const/high16 v4, 0x43fa0000
    iget-object v5, p0, Lcom/termux/overlay/OverlayService$OverlayView;->paint:Landroid/graphics/Paint;

    invoke-virtual/range {v0 .. v5}, Landroid/graphics/Canvas;->drawRect(FFFFLandroid/graphics/Paint;)V
    return-void
.end method
