#include <jni.h>
#include <math.h>

static void mat4_mul_vec4(const jfloat *m, const jfloat *v, jfloat *o) {
    // Column-major matrix multiplied by a column vector.
    for (int r=0; r<4; ++r)
        o[r]=m[r]*v[0]+m[4+r]*v[1]+m[8+r]*v[2]+m[12+r]*v[3];
}

JNIEXPORT jfloatArray JNICALL
Java_org_maxess_projectionlab_ProjectionView_nativeProject(
        JNIEnv *env, jclass clazz, jfloatArray worldArray,
        jfloatArray viewArray, jfloatArray projectionArray,
        jfloat width, jfloat height) {
    (void)clazz;
    jfloat out[4]={NAN,NAN,NAN,0.0f};
    if(!worldArray||!viewArray||!projectionArray||
       (*env)->GetArrayLength(env,worldArray)<3||
       (*env)->GetArrayLength(env,viewArray)<16||
       (*env)->GetArrayLength(env,projectionArray)<16||
       !(width>0.0f)||!(height>0.0f)) goto done;
    jfloat world[3], view[16], projection[16];
    (*env)->GetFloatArrayRegion(env,worldArray,0,3,world);
    (*env)->GetFloatArrayRegion(env,viewArray,0,16,view);
    (*env)->GetFloatArrayRegion(env,projectionArray,0,16,projection);
    if((*env)->ExceptionCheck(env)) goto done;
    const jfloat p[4]={world[0],world[1],world[2],1.0f};
    jfloat camera[4], clip[4];
    mat4_mul_vec4(view,p,camera);
    mat4_mul_vec4(projection,camera,clip);
    if(!isfinite(clip[0])||!isfinite(clip[1])||
       !isfinite(clip[3])||clip[3]<=0.000001f) goto done;
    jfloat nx=clip[0]/clip[3], ny=clip[1]/clip[3];
    if(!isfinite(nx)||!isfinite(ny)) goto done;
    out[0]=(nx+1.0f)*0.5f*width;
    out[1]=(1.0f-ny)*0.5f*height;
    out[2]=clip[3]; out[3]=1.0f;
done:
    jfloatArray result=(*env)->NewFloatArray(env,4);
    if(result) (*env)->SetFloatArrayRegion(env,result,0,4,out);
    return result;
}
