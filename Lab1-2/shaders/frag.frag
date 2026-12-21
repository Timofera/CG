#version 450

layout(location = 0) in vec3 worldPosition;
layout(location = 1) in vec3 worldNormal;

layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0, std140) uniform SceneData {
    mat4 viewProjection;
    vec4 cameraPosition;
    vec4 ambientColor;
    vec4 directionalDirection;
    vec4 directionalColorIntensity;
} scene;

layout(set = 1, binding = 0, std140) uniform ModelData {
    mat4 model;
    vec4 albedo;
    vec4 specularColor;
    vec4 materialParameters;
} material;

vec3 blinnPhong(
    vec3 N,
    vec3 V,
    vec3 L,
    vec3 radiance,
    vec3 albedoColor,
    vec3 specular,
    float shininess
) {
    float NdotL = max(dot(N, L), 0.0);

    vec3 diffuse = albedoColor * NdotL;

    vec3 H = normalize(V + L);

    float spec = 0.0;

    if (NdotL > 0.0) {
        spec = pow(
            max(dot(N, H), 0.0),
            max(shininess, 1.0)
        );
    }

    return (diffuse + specular * spec) * radiance;
}

void main()
{
    vec3 albedoColor = material.albedo.rgb;
    vec3 specular = material.specularColor.rgb;
    float shininess = material.materialParameters.x;

    vec3 N = normalize(worldNormal);
    vec3 V = normalize(scene.cameraPosition.xyz - worldPosition);

    // Окружающее освещение.
    vec3 result =
        albedoColor *
        scene.ambientColor.rgb *
        scene.ambientColor.a;

    // Единственный направленный источник света.
    vec3 directionalL =
        normalize(-scene.directionalDirection.xyz);

    vec3 directionalRadiance =
        scene.directionalColorIntensity.rgb *
        scene.directionalColorIntensity.a;

    result += blinnPhong(
        N, V, directionalL,
        directionalRadiance,
        albedoColor, specular, shininess
    );

    // Простое тональное отображение.
    result = result / (vec3(1.0) + result);

    outColor = vec4(result, material.albedo.a);
}