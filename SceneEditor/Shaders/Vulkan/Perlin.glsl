float perlinFade(float t)
{
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}
const int p[256] = int[256](151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,
        140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,247,120,234,75,0,26,197,
        62,94,252,219,203,117,35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,
        168,68,175,74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,
        133,230,220,105,92,41,55,46,245,40,244,102,143,54,65,25,63,161,1,216,80,73,
        209,76,132,187,208,89,18,169,200,196,135,130,116,188,159,86,164,100,109,198,
        173,186,3,64,52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,207,
        206,59,227,47,16,58,17,182,189,28,42,223,183,170,213,119,248,152,2,44,154,
        163,70,221,153,101,155,167,43,172,9,129,22,39,253,19,98,108,110,79,113,224,
        232,178,185,112,104,218,246,97,228,251,34,242,193,238,210,144,12,191,179,
        162,241,81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,184,84,
        204,176,115,121,50,45,127,4,150,254,138,236,205,93,222,114,67,29,24,72,243,
        141,128,195,78,66,215,61,156,180);
int perlinPerm(int i)
{
    return p[(i % 256 + 256) % 256];
}
float perlinGradient(int h, vec3 d)
{
    int n = h & 15;
    float u = n < 8 ? d.x : d.y;
    float v = n < 4 ? d.y : (n == 12 || n == 14 ? d.x : d.z);
    return ((n & 1) != 0 ? -u : u) + ((n & 2) != 0 ? -v : v);
}
float perlinNoise(vec3 p)
{
    ivec3 cell = ivec3(floor(p));
    vec3 d = fract(p);
    vec3 f = vec3(perlinFade(d.x), perlinFade(d.y), perlinFade(d.z));
    float value[2][2][2];
    for (int z = 0; z < 2; ++z)
    {
        for (int y = 0; y < 2; ++y)
        {
            for (int x = 0; x < 2; ++x)
            {
                int h = perlinPerm(perlinPerm(perlinPerm(cell.x + x) + cell.y + y) + cell.z + z);
                value[x][y][z] = perlinGradient(h, d - vec3(x, y, z));
            }
        }
    }
    float x00 = mix(value[0][0][0], value[1][0][0], f.x);
    float x10 = mix(value[0][1][0], value[1][1][0], f.x);
    float x01 = mix(value[0][0][1], value[1][0][1], f.x);
    float x11 = mix(value[0][1][1], value[1][1][1], f.x);
    return mix(mix(x00, x10, f.y), mix(x01, x11, f.y), f.z);
}
vec3 perlinPoint(vec3 point)
{
    if (drawData.perlin.x < 0.5 || drawData.perlin.y == 0.0)
    {
        return point;
    }
    vec3 samplePoint = point * drawData.perlin.z;
    return point + vec3(perlinNoise(samplePoint),
        perlinNoise(samplePoint + vec3(0.0, 0.0, 151.0)),
        perlinNoise(samplePoint + vec3(0.0, 0.0, 160.0))) * drawData.perlin.y;
}
