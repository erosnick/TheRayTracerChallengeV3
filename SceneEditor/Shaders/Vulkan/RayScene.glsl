// CPU RayObject 对应 std430，binding 1/2 为对象/三角形，binding 3 为 std140 场景常量。
struct ObjectData
{
    mat4 inverseModel;
    mat4 normalModel;
    mat4 inversePattern;
    mat4 gradientTransform;
    vec4 color;
    vec4 material;
    vec4 pbr;
    vec4 patternA;
    vec4 patternB;
    vec4 gradient;
    vec4 perlin;
    vec4 optical;
    ivec4 type;
};

struct TriangleData
{
    vec4 a;
    vec4 b;
    vec4 c;
};

layout(set = 0, std430, binding = 1) readonly buffer SceneObjects
{
    ObjectData objects[];
};
layout(set = 0, std430, binding = 2) readonly buffer SceneTriangles
{
    TriangleData triangles[];
};
layout(set = 0, binding = 5) uniform samplerCube iblSky;
layout(set = 0, binding = 6) uniform samplerCube iblDiffuse;
layout(set = 0, binding = 7) uniform samplerCube iblSpecular;
layout(set = 0, binding = 8) uniform sampler2D iblBrdf;

layout(set = 0, binding = 3, std140) uniform SceneData
{
    ivec4 resolutionData; // width, height, object count, ray bounces
    vec4 cameraPosition;
    vec4 forward;
    vec4 right;
    vec4 up;
    vec4 cameraScale;
    vec4 lightPosition;
    vec4 lightIntensity;
    vec4 lightDirection;
    vec4 backgroundColor;
    vec4 iblData;
    vec4 iblRotation;
} sceneData;
const int kSphere = 0;
const int kPlane = 1;
const int kCube = 2;
const int kMesh = 3;
const int kStripe = 1;
const int kGradient = 2;
const int kRing = 3;
const int kCheckers = 4;
const float kRayEpsilon = 0.0001;
const float kGamma = 2.2;
const int kMaxShadowLayers = 16;
const float kDirectionalLight = 1.0;
const float kSpotLight = 2.0;
const float kRayLimit = 1e30;
const int kPermutation[256] = int[256](151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,
    140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,247,120,234,75,0,26,197,62,
    94,252,219,203,117,35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,168,
    68,175,74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,133,
    230,220,105,92,41,55,46,245,40,244,102,143,54,65,25,63,161,1,216,80,73,209,
    76,132,187,208,89,18,169,200,196,135,130,116,188,159,86,164,100,109,198,173,
    186,3,64,52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,207,206,
    59,227,47,16,58,17,182,189,28,42,223,183,170,213,119,248,152,2,44,154,163,
    70,221,153,101,155,167,43,172,9,129,22,39,253,19,98,108,110,79,113,224,232,
    178,185,112,104,218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,241,
    81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,184,84,204,176,
    115,121,50,45,127,4,150,254,138,236,205,93,222,114,67,29,24,72,243,141,128,
    195,78,66,215,61,156,180);
float perlinFade(float t) { return t*t*t*(t*(t*6.0-15.0)+10.0); }
float perlinGradient(int h, vec3 d)
{
    int n = h & 15;
    float u = n < 8 ? d.x : d.y;
    float v = n < 4 ? d.y : (n == 12 || n == 14 ? d.x : d.z);
    return ((n & 1) != 0 ? -u : u) + ((n & 2) != 0 ? -v : v);
}
float perlinNoise(vec3 p)
{
    ivec3 c = ivec3(floor(p));
    vec3 d = fract(p);
    vec3 f = vec3(perlinFade(d.x), perlinFade(d.y), perlinFade(d.z));
    float n[2][2][2];
    for (int z = 0; z < 2; ++z)
    {
        for (int y = 0; y < 2; ++y)
        {
            for (int x = 0; x < 2; ++x)
            {
                int h = kPermutation[(kPermutation[(kPermutation[(c.x+x)&255]+c.y+y)&255]+c.z+z)&255];
                n[x][y][z] = perlinGradient(h, d-vec3(x,y,z));
            }
        }
    }
    float a=mix(n[0][0][0],n[1][0][0],f.x), b=mix(n[0][1][0],n[1][1][0],f.x);
    float c0=mix(n[0][0][1],n[1][0][1],f.x), d0=mix(n[0][1][1],n[1][1][1],f.x);
    return mix(mix(a,b,f.y),mix(c0,d0,f.y),f.z);
}
vec3 perlinPoint(vec3 p, vec4 settings)
{
    if (settings.x < 0.5 || settings.y == 0.0)
    {
        return p;
    }
    vec3 s=p*settings.z;
    return p+vec3(perlinNoise(s),perlinNoise(s+vec3(0,0,151)),
        perlinNoise(s+vec3(0,0,160)))*settings.y;
}

struct Hit
{
    float distance;
    vec3 position;
    vec3 normal;
    int objectIndex;
};
